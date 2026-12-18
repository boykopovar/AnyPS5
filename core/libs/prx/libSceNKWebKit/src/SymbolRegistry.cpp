/*
 * Copyright (C) 2015 Yusuke Suzuki <utatane.tea@gmail.com>.
 * Copyright (C) 2019-2022 Apple Inc. All rights reserved.
 *
 * Derived from Source/WTF/wtf/text/SymbolRegistry.h@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
 * Derived from Source/WTF/wtf/text/SymbolRegistry.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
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
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. AND ITS CONTRIBUTORS ``AS IS''
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO,
 * THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL APPLE INC. OR ITS CONTRIBUTORS
 * BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF
 * THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "prx/libc/include/General.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/SymbolRegistryAbi.hpp"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <utility>

namespace NKWebKit::WtfAbi {

namespace {

constexpr std::size_t MetadataSize = 4 * sizeof(unsigned);
constexpr unsigned MinimumTableSize = 8;
constexpr unsigned MaxTableSize = 1u << 28;
constexpr unsigned MaxExpandableTableSize = 0x40000000u;
constexpr unsigned MinLoad = 6;
constexpr unsigned SmallMaxLoadNumerator = 3;
constexpr unsigned SmallMaxLoadDenominator = 4;
constexpr unsigned LargeMaxLoadNumerator = 1;
constexpr unsigned LargeMaxLoadDenominator = 2;
constexpr unsigned MaxSmallTableCapacity = 1024;
constexpr int TableSizeOffset = -1;
constexpr int TableSizeMaskOffset = -2;
constexpr int KeyCountOffset = -3;
constexpr int DeletedCountOffset = -4;

struct TableMetadata {
    unsigned deletedCount;
    unsigned keyCount;
    unsigned tableSizeMask;
    unsigned tableSize;
};

static_assert(sizeof(TableMetadata) == MetadataSize);

StringImpl* DeletedBucket() {
    return reinterpret_cast<StringImpl*>(~std::uintptr_t(0));
}

bool IsEmptyBucket(const StringImpl* bucket) {
    return !bucket;
}

bool IsDeletedBucket(const StringImpl* bucket) {
    return bucket == DeletedBucket();
}

unsigned* Metadata(StringImpl** table) {
    return reinterpret_cast<unsigned*>(table);
}

bool IsPowerOfTwo(unsigned value) {
    return value != 0 && (value & (value - 1u)) == 0;
}

bool ShouldExpand(std::uint64_t keyAndDeletedCount, std::uint64_t tableSize) {
    if (tableSize <= MaxSmallTableCapacity)
        return keyAndDeletedCount * SmallMaxLoadDenominator >= tableSize * SmallMaxLoadNumerator;
    return keyAndDeletedCount * LargeMaxLoadDenominator >= tableSize * LargeMaxLoadNumerator;
}

void ValidateTableHeader(StringImpl** table, TableMetadata& metadata) {
    const auto base = reinterpret_cast<std::uintptr_t>(table);
    if (base < MetadataSize) throw std::invalid_argument("WTF::SymbolRegistry: invalid table pointer");
    if (!GuestCopyIn_nid_no_patch(&metadata, reinterpret_cast<const unsigned char*>(table) - MetadataSize, MetadataSize))
        throw std::invalid_argument("WTF::SymbolRegistry: unreadable table metadata");
    if (!IsPowerOfTwo(metadata.tableSize) || metadata.tableSize < MinimumTableSize || metadata.tableSize > MaxTableSize)
        throw std::invalid_argument("WTF::SymbolRegistry: invalid table size");
    if (metadata.tableSizeMask != metadata.tableSize - 1u)
        throw std::invalid_argument("WTF::SymbolRegistry: inconsistent table mask");
    if (static_cast<std::uint64_t>(metadata.keyCount) + metadata.deletedCount > metadata.tableSize)
        throw std::invalid_argument("WTF::SymbolRegistry: invalid table counts");
}

StringImpl* LoadBucket(StringImpl** table, unsigned index) {
    StringImpl* value = nullptr;
    if (!GuestCopyIn_nid_no_patch(&value, table + index, sizeof(value)))
        throw std::invalid_argument("WTF::SymbolRegistry: unreadable table bucket");
    return value;
}

void StoreBucket(StringImpl** table, unsigned index, StringImpl* value) {
    if (!GuestCopyOut_nid_no_patch(table + index, &value, sizeof(value)))
        throw std::invalid_argument("WTF::SymbolRegistry: unwritable table bucket");
}

unsigned ComputeHash(const StringImpl* key) {
    StringImpl snapshot{};
    if (!GuestCopyIn_nid_no_patch(&snapshot, key, sizeof(snapshot)))
        throw std::invalid_argument("WTF::SymbolRegistry: unreadable string");
    if (snapshot.length && !snapshot.data)
        throw std::invalid_argument("WTF::SymbolRegistry: null string data");
    const unsigned existing = snapshot.hashAndFlags >> StringHashFlagCount;
    return existing ? existing : _ZNK3WTF10StringImpl12hashSlowCaseEv(key);
}

StringImpl** AllocateTable(unsigned tableSize) {
    if (!IsPowerOfTwo(tableSize) || tableSize < MinimumTableSize || tableSize > MaxTableSize)
        throw std::length_error("WTF::SymbolRegistry: invalid table allocation size");
    const std::size_t bytes = MetadataSize + std::size_t(tableSize) * sizeof(StringImpl*);
    auto* storage = static_cast<unsigned char*>(_ZN3WTF16fastZeroedMallocEm(bytes));
    if (!storage) throw std::bad_alloc();
    auto* table = reinterpret_cast<StringImpl**>(storage + MetadataSize);
    Metadata(table)[TableSizeOffset] = tableSize;
    Metadata(table)[TableSizeMaskOffset] = tableSize - 1u;
    Metadata(table)[KeyCountOffset] = 0u;
    Metadata(table)[DeletedCountOffset] = 0u;
    return table;
}

void FreeTable(StringImpl** table) {
    _ZN3WTF8fastFreeEPv(reinterpret_cast<unsigned char*>(table) - MetadataSize);
}

StringImpl** LookupForReinsert(StringImpl** table, const StringImpl* key) {
    const unsigned sizeMask = Metadata(table)[TableSizeMaskOffset];
    unsigned i = ComputeHash(key) & sizeMask;
    unsigned probeCount = 0u;
    while (probeCount <= sizeMask) {
        StringImpl** entry = table + i;
        if (IsEmptyBucket(*entry)) return entry;
        ++probeCount;
        i = (i + probeCount) & sizeMask;
    }
    throw std::length_error("WTF::SymbolRegistry: table full during rehash");
}

StringImpl** Rehash(SymbolRegistry& registry, unsigned newTableSize, StringImpl** entry) {
    StringImpl** oldTable = registry.table;
    unsigned oldTableSize = 0u;
    unsigned oldKeyCount = 0u;
    if (oldTable) {
        TableMetadata oldMeta{};
        ValidateTableHeader(oldTable, oldMeta);
        oldTableSize = oldMeta.tableSize;
        oldKeyCount = oldMeta.keyCount;
    }
    StringImpl** table = AllocateTable(newTableSize);
    Metadata(table)[KeyCountOffset] = oldKeyCount;
    StringImpl** newEntry = nullptr;
    try {
        for (unsigned i = 0u; i != oldTableSize; ++i) {
            StringImpl* value = LoadBucket(oldTable, i);
            if (IsEmptyBucket(value) || IsDeletedBucket(value)) continue;
            StringImpl** reinserted = LookupForReinsert(table, value);
            *reinserted = value;
            if (oldTable + i == entry) newEntry = reinserted;
        }
    } catch (...) {
        FreeTable(table);
        throw;
    }
    if (!GuestCopyOut_nid_no_patch(&registry.table, &table, sizeof(table))) {
        FreeTable(table);
        throw std::invalid_argument("WTF::SymbolRegistry: unwritable registry");
    }
    registry.table = table;
    if (oldTable) FreeTable(oldTable);
    return newEntry;
}

StringImpl** Expand(SymbolRegistry& registry, StringImpl** entry) {
    unsigned oldSize = 0u;
    unsigned oldKeyCount = 0u;
    if (registry.table) {
        TableMetadata meta{};
        ValidateTableHeader(registry.table, meta);
        oldSize = meta.tableSize;
        oldKeyCount = meta.keyCount;
    }
    unsigned newSize;
    if (!oldSize) {
        newSize = MinimumTableSize;
    } else if (static_cast<std::uint64_t>(oldKeyCount) * MinLoad < static_cast<std::uint64_t>(oldSize) * 2u) {
        newSize = oldSize;
    } else {
        if (oldSize > MaxExpandableTableSize || oldSize > MaxTableSize / 2u)
            throw std::length_error("WTF::SymbolRegistry: table cannot grow further");
        newSize = oldSize * 2u;
    }
    return Rehash(registry, newSize, entry);
}

RegisteredSymbolImpl* ValidateRegisteredSymbol(StringImpl* value) {
    RegisteredSymbolImpl snapshot{};
    if (!GuestCopyIn_nid_no_patch(&snapshot, value, sizeof(snapshot)))
        throw std::invalid_argument("WTF::SymbolRegistry: unreadable symbol entry");
    if (!(snapshot.hashAndFlags & StringHashFlagSymbol) || !(snapshot.flags & SymbolFlagIsRegistered))
        throw std::invalid_argument("WTF::SymbolRegistry: non-registered symbol entry");
    return static_cast<RegisteredSymbolImpl*>(value);
}

void RemoveFromRegistry(SymbolRegistry* registry, RegisteredSymbolImpl* symbol) {
    SymbolRegistry regSnap{};
    if (!GuestCopyIn_nid_no_patch(&regSnap, registry, sizeof(regSnap)) || !regSnap.table) return;
    TableMetadata meta{};
    ValidateTableHeader(regSnap.table, meta);
    const unsigned hash = ComputeHash(symbol);
    unsigned i = hash & meta.tableSizeMask;
    unsigned probeCount = 0u;
    while (probeCount <= meta.tableSizeMask) {
        StringImpl* candidate = LoadBucket(regSnap.table, i);
        if (IsEmptyBucket(candidate)) return;
        if (candidate == symbol) {
            StoreBucket(regSnap.table, i, DeletedBucket());
            unsigned* raw = Metadata(regSnap.table);
            if (!GuestWritable_nid_no_patch(reinterpret_cast<unsigned char*>(regSnap.table) - MetadataSize, MetadataSize))
                throw std::invalid_argument("WTF::SymbolRegistry: unwritable table metadata");
            raw[DeletedCountOffset] += 1u;
            raw[KeyCountOffset] -= 1u;
            return;
        }
        ++probeCount;
        i = (i + probeCount) & meta.tableSizeMask;
    }
}

RegisteredSymbolImpl* CreateRegisteredSymbol(StringImpl* keyImpl, SymbolRegistry* registry, SymbolRegistryType type) {
    StringImpl keySnap{};
    if (!GuestCopyIn_nid_no_patch(&keySnap, keyImpl, sizeof(keySnap)))
        throw std::invalid_argument("WTF::SymbolRegistry: unreadable key string");
    if (keySnap.length && !keySnap.data)
        throw std::invalid_argument("WTF::SymbolRegistry: null key character buffer");
    StringImpl* owner = keyImpl;
    if ((keySnap.hashAndFlags & StringBufferMask) == StringBufferSubstring) {
        if (!GuestCopyIn_nid_no_patch(&owner, reinterpret_cast<const unsigned char*>(keyImpl) + sizeof(StringImpl), sizeof(owner)))
            throw std::invalid_argument("WTF::SymbolRegistry: unreadable substring owner");
        if (!owner) throw std::invalid_argument("WTF::SymbolRegistry: null substring owner");
        StringImpl ownerSnap{};
        if (!GuestCopyIn_nid_no_patch(&ownerSnap, owner, sizeof(ownerSnap)))
            throw std::invalid_argument("WTF::SymbolRegistry: unreadable substring owner header");
        if ((ownerSnap.hashAndFlags & StringBufferMask) == StringBufferSubstring)
            throw std::invalid_argument("WTF::SymbolRegistry: nested substring owner");
    }
    if (!GuestWritable_nid_no_patch(owner, sizeof(StringImpl)))
        throw std::invalid_argument("WTF::SymbolRegistry: unwritable key owner");
    auto* symbol = static_cast<RegisteredSymbolImpl*>(_ZN3WTF10fastMallocEm(sizeof(RegisteredSymbolImpl)));
    if (!symbol) throw std::bad_alloc();
    owner->refCount += StringRefCountIncrement;
    const bool is8Bit = (keySnap.hashAndFlags & StringHashFlag8Bit) != 0u;
    symbol->refCount = StringRefCountIncrement * 2u;
    symbol->length = keySnap.length;
    symbol->data = keySnap.data;
    symbol->hashAndFlags = (is8Bit ? StringHashFlag8Bit : 0u) | StringHashFlagSymbol | StringBufferSubstring;
    symbol->owner = owner;
    symbol->hashForSymbolShiftedWithFlagCount = _ZN3WTF10SymbolImpl17nextHashForSymbolEv();
    symbol->flags = (type == SymbolRegistryType::PrivateSymbol)
        ? (SymbolFlagIsRegistered | SymbolFlagIsPrivate)
        : SymbolFlagIsRegistered;
    symbol->symbolRegistry = registry;
    return symbol;
}

void DestroyRegistry(SymbolRegistry* self) {
    if (!self) throw std::invalid_argument("WTF::SymbolRegistry: null registry");
    SymbolRegistry snapshot{};
    if (!GuestCopyIn_nid_no_patch(&snapshot, self, sizeof(snapshot)))
        throw std::invalid_argument("WTF::SymbolRegistry: unreadable registry");
    if (!GuestWritable_nid_no_patch(self, sizeof(*self)))
        throw std::invalid_argument("WTF::SymbolRegistry: unwritable registry");
    StringImpl** table = snapshot.table;
    if (!table) return;
    TableMetadata meta{};
    ValidateTableHeader(table, meta);
    for (unsigned i = 0u; i < meta.tableSize; ++i) {
        StringImpl* entry = LoadBucket(table, i);
        if (IsEmptyBucket(entry) || IsDeletedBucket(entry)) continue;
        ValidateRegisteredSymbol(entry);
    }
    self->table = nullptr;
    for (unsigned i = 0u; i < meta.tableSize; ++i) {
        StringImpl* entry = LoadBucket(table, i);
        if (IsEmptyBucket(entry) || IsDeletedBucket(entry)) continue;
        auto* symbol = static_cast<RegisteredSymbolImpl*>(entry);
        if (GuestWritable_nid_no_patch(&symbol->symbolRegistry, sizeof(symbol->symbolRegistry)))
            symbol->symbolRegistry = nullptr;
    }
    for (unsigned i = 0u; i < meta.tableSize; ++i) {
        StringImpl* entry = LoadBucket(table, i);
        if (IsEmptyBucket(entry) || IsDeletedBucket(entry)) continue;
        ReleaseRegisteredSymbol(entry);
    }
    FreeTable(table);
}

}  // namespace

void ReleaseRegisteredSymbol(StringImpl* impl) {
    if (!impl) return;
    if (impl->refCount & StringRefCountFlagIsStatic) {
        if (impl->refCount >= StringRefCountIncrement + StringRefCountFlagIsStatic)
            impl->refCount -= StringRefCountIncrement;
        return;
    }
    if (impl->refCount != StringRefCountIncrement) {
        impl->refCount -= StringRefCountIncrement;
        return;
    }
    if ((impl->hashAndFlags & StringHashFlagSymbol) && (impl->hashAndFlags & StringBufferMask) == StringBufferSubstring) {
        auto* symbol = static_cast<RegisteredSymbolImpl*>(impl);
        if ((symbol->flags & SymbolFlagIsRegistered) && symbol->symbolRegistry) {
            SymbolRegistry* registry = std::exchange(symbol->symbolRegistry, nullptr);
            RemoveFromRegistry(registry, symbol);
        }
        StringImpl* owner = symbol->owner;
        _ZN3WTF8fastFreeEPv(symbol);
        Release(owner);
        return;
    }
    Release(impl);
}

}  // namespace NKWebKit::WtfAbi

extern "C" {

NKWebKit::WtfAbi::RegisteredSymbolRef APS5_VABI _ZN3WTF14SymbolRegistry12symbolForKeyERKNS_6StringE(
    NKWebKit::WtfAbi::SymbolRegistry* self, const NKWebKit::WtfAbi::String& key) {
    using namespace NKWebKit::WtfAbi;
    if (!self) throw std::invalid_argument("WTF::SymbolRegistry::symbolForKey: null registry");
    SymbolRegistry regSnap{};
    if (!GuestCopyIn_nid_no_patch(&regSnap, self, sizeof(regSnap)))
        throw std::invalid_argument("WTF::SymbolRegistry::symbolForKey: unreadable registry");
    if (regSnap.symbolType != SymbolRegistryType::PublicSymbol && regSnap.symbolType != SymbolRegistryType::PrivateSymbol)
        throw std::invalid_argument("WTF::SymbolRegistry::symbolForKey: invalid symbol registry type");
    if (!GuestWritable_nid_no_patch(self, sizeof(*self)))
        throw std::invalid_argument("WTF::SymbolRegistry::symbolForKey: unwritable registry");
    StringImpl* keyImpl = nullptr;
    if (!GuestCopyIn_nid_no_patch(&keyImpl, &key, sizeof(keyImpl)))
        throw std::invalid_argument("WTF::SymbolRegistry::symbolForKey: unreadable key");
    if (!keyImpl) throw std::invalid_argument("WTF::SymbolRegistry::symbolForKey: null key");
    const unsigned hash = ComputeHash(keyImpl);
    if (!self->table) Expand(*self, nullptr);
    StringImpl** table = self->table;
    TableMetadata meta{};
    ValidateTableHeader(table, meta);
    unsigned i = hash & meta.tableSizeMask;
    unsigned probeCount = 0u;
    StringImpl** deletedEntry = nullptr;
    StringImpl** entry = nullptr;
    while (probeCount <= meta.tableSizeMask) {
        entry = table + i;
        StringImpl* candidate = LoadBucket(table, i);
        if (IsEmptyBucket(candidate)) break;
        if (IsDeletedBucket(candidate)) {
            if (!deletedEntry) deletedEntry = entry;
        } else {
            RegisteredSymbolImpl* existing = ValidateRegisteredSymbol(candidate);
            if (_ZN3WTF5equalEPKNS_10StringImplES2_(existing, keyImpl)) {
                if (!GuestWritable_nid_no_patch(&existing->refCount, sizeof(existing->refCount)))
                    throw std::invalid_argument("WTF::SymbolRegistry::symbolForKey: unwritable symbol entry");
                existing->refCount += StringRefCountIncrement;
                return RegisteredSymbolRef(existing);
            }
        }
        ++probeCount;
        i = (i + probeCount) & meta.tableSizeMask;
    }
    if (!entry) throw std::length_error("WTF::SymbolRegistry::symbolForKey: table full");
    if (deletedEntry) entry = deletedEntry;
    if (!GuestWritable_nid_no_patch(reinterpret_cast<unsigned char*>(table) - MetadataSize, MetadataSize) ||
        !GuestWritable_nid_no_patch(entry, sizeof(*entry)))
        throw std::invalid_argument("WTF::SymbolRegistry::symbolForKey: unwritable table");
    RegisteredSymbolImpl* symbol = CreateRegisteredSymbol(keyImpl, self, regSnap.symbolType);
    if (deletedEntry) Metadata(table)[DeletedCountOffset] -= 1u;
    *entry = symbol;
    Metadata(table)[KeyCountOffset] += 1u;
    RegisteredSymbolRef result(symbol);
    if (ShouldExpand(static_cast<std::uint64_t>(Metadata(table)[KeyCountOffset]) + Metadata(table)[DeletedCountOffset],
                     meta.tableSize))
        Expand(*self, entry);
    return result;
}

void APS5_VABI _ZN3WTF14SymbolRegistryD1Ev(NKWebKit::WtfAbi::SymbolRegistry* self) {
    NKWebKit::WtfAbi::DestroyRegistry(self);
}

void APS5_VABI _ZN3WTF14SymbolRegistryD2Ev(NKWebKit::WtfAbi::SymbolRegistry* self) {
    NKWebKit::WtfAbi::DestroyRegistry(self);
}

}
