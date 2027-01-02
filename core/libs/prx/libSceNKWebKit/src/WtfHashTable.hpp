// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WTF/wtf/HashTable.h
/*
 * Copyright (C) 2005-2019 Apple Inc. All rights reserved.
 * Copyright (C) 2008 David Levin <levin@chromium.org>
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Library General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Library General Public License for more details.
 *
 * You should have received a copy of the GNU Library General Public License
 * along with this library; see the file COPYING.LIB.  If not, write to
 * the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
 * Boston, MA 02110-1301, USA.
 *
 */

#pragma once

#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <new>
#include <utility>

namespace NKWebKit::WtfAbi {

inline unsigned HashPointer(const void* pointer) {
    std::uint64_t key = reinterpret_cast<std::uintptr_t>(pointer);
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

inline unsigned DoubleHash(unsigned key) {
    key = ~key + (key >> 23);
    key ^= (key << 12);
    key ^= (key >> 7);
    key ^= (key << 2);
    key ^= (key >> 20);
    return key;
}

struct DoubleHashProbe {
    unsigned step;

    explicit DoubleHashProbe(unsigned hash) : step(1 | DoubleHash(hash)) {}
    unsigned Next() const { return step; }
};

struct ProgramProbe {
    unsigned step{0};
    unsigned growth{1};

    explicit ProgramProbe(unsigned hash) {
        if (ProgramWebKitVersion() == WebKitVersion::V616) return;
        step = 1U | DoubleHash(hash);
        growth = 0;
    }
    unsigned Next() { return step += growth; }
};

template<typename TTraits, typename TProbe = DoubleHashProbe>
struct HashTable {
    using Entry = typename TTraits::Entry;
    using Key = typename TTraits::Key;

    struct AddResult {
        Entry* entry;
        bool isNewEntry;
    };

    Entry* table{nullptr};

    unsigned TableSize() const { return table ? Metadata()[3] : 0; }
    unsigned KeyCount() const { return table ? Metadata()[1] : 0; }
    unsigned DeletedCount() const { return table ? Metadata()[0] : 0; }

    Entry* Find(const Key& key) const {
        if (!table) return nullptr;
        const unsigned mask = Metadata()[2];
        const unsigned hash = TTraits::Hash(key);
        TProbe probe(hash);
        for (unsigned index = hash & mask;; index = (index + probe.Next()) & mask) {
            Entry& entry = table[index];
            if (TTraits::IsEmpty(entry)) return nullptr;
            if (!TTraits::IsDeleted(entry) && TTraits::Matches(entry, key)) return &entry;
        }
    }

    AddResult Add(const Key& key) {
        const unsigned hash = TTraits::Hash(key);
        if (!table) expand(nullptr);
        const unsigned mask = Metadata()[2];
        TProbe probe(hash);
        Entry* deleted = nullptr;
        Entry* entry = nullptr;
        for (unsigned index = hash & mask;; index = (index + probe.Next()) & mask) {
            entry = table + index;
            if (TTraits::IsEmpty(*entry)) break;
            if (TTraits::IsDeleted(*entry)) deleted = entry;
            else if (TTraits::Matches(*entry, key)) return {entry, false};
        }
        if (deleted) {
            entry = deleted;
            --Metadata()[0];
        }
        new (entry) Entry{};
        TTraits::Store(*entry, key);
        ++Metadata()[1];
        if (shouldExpand()) entry = expand(entry);
        return {entry, true};
    }

    void Remove(Entry* entry) {
        entry->~Entry();
        TTraits::MarkDeleted(*entry);
        ++Metadata()[0];
        --Metadata()[1];
        if (KeyCount() * MinLoad < TableSize() && TableSize() > MinimumTableSize) rehash(TableSize() / 2, nullptr);
    }

    template<typename TFunction>
    void ForEach(TFunction function) const {
        const unsigned size = TableSize();
        for (unsigned index = 0; index < size; ++index) {
            if (IsUsed(table[index])) function(table[index]);
        }
    }

    void Destroy() {
        if (!table) return;
        ForEach([](Entry& entry) { entry.~Entry(); });
        release(std::exchange(table, nullptr));
    }

private:
    static constexpr std::size_t MetadataSize = 4 * sizeof(unsigned);
    static constexpr unsigned MinimumTableSize = 8;
    static constexpr unsigned MinLoad = 6;
    static constexpr unsigned MaxSmallTableCapacity = 1024;

    static bool IsUsed(const Entry& entry) { return !TTraits::IsEmpty(entry) && !TTraits::IsDeleted(entry); }

    unsigned* Metadata() const { return reinterpret_cast<unsigned*>(table) - 4; }

    bool shouldExpand() const {
        const std::uint64_t used = static_cast<std::uint64_t>(KeyCount()) + DeletedCount();
        const std::uint64_t size = TableSize();
        return size <= MaxSmallTableCapacity ? used * 4 >= size * 3 : used * 2 >= size;
    }

    Entry* expand(Entry* entry) {
        const unsigned size = TableSize();
        if (!size) return rehash(MinimumTableSize, entry);
        return rehash(KeyCount() * MinLoad < size * 2 ? size : size * 2, entry);
    }

    Entry* rehash(unsigned newSize, Entry* tracked) {
        const unsigned oldSize = TableSize();
        const unsigned keyCount = KeyCount();
        Entry* oldTable = table;
        const std::size_t bytes = MetadataSize + newSize * sizeof(Entry);
        void* storage = _ZN3WTF10fastMallocEm(bytes);
        std::memset(storage, 0, bytes);
        table = reinterpret_cast<Entry*>(static_cast<unsigned char*>(storage) + MetadataSize);
        Metadata()[0] = 0;
        Metadata()[1] = keyCount;
        Metadata()[2] = newSize - 1;
        Metadata()[3] = newSize;
        Entry* result = nullptr;
        for (unsigned index = 0; index < oldSize; ++index) {
            Entry& old = oldTable[index];
            if (!IsUsed(old)) continue;
            Entry* moved = reinsert(std::move(old));
            old.~Entry();
            if (&old == tracked) result = moved;
        }
        release(oldTable);
        return result;
    }

    Entry* reinsert(Entry&& entry) {
        const unsigned mask = Metadata()[2];
        const unsigned hash = TTraits::Hash(TTraits::KeyOf(entry));
        TProbe probe(hash);
        unsigned index = hash & mask;
        while (!TTraits::IsEmpty(table[index])) index = (index + probe.Next()) & mask;
        return new (table + index) Entry(std::move(entry));
    }

    static void release(Entry* storage) {
        if (storage) _ZN3WTF8fastFreeEPv(reinterpret_cast<unsigned char*>(storage) - MetadataSize);
    }
};

}  // namespace NKWebKit::WtfAbi
