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

#include "prx/libSceNKWebKit/src/WtfHashTable.hpp"

#include <algorithm>
#include <bit>
#include <cstdint>
#include <limits>

namespace NKWebKit::WtfAbi {

inline unsigned HashInteger(unsigned key) {
    key += ~(key << 15);
    key ^= (key >> 10);
    key += (key << 3);
    key ^= (key >> 6);
    key += ~(key << 11);
    key ^= (key >> 16);
    return key;
}

template<typename TEntry, int TEntry::*TKey>
struct IntegerKeyTraits {
    using Entry = TEntry;
    using Key = int;

    static bool IsEmpty(const Entry& entry) { return !(entry.*TKey); }
    static bool IsDeleted(const Entry& entry) { return entry.*TKey == -1; }
    static bool Matches(const Entry& entry, Key key) { return entry.*TKey == key; }
    static void Store(Entry& entry, Key key) { entry.*TKey = key; }
    static void MarkDeleted(Entry& entry) { entry.*TKey = -1; }
    static Key KeyOf(const Entry& entry) { return entry.*TKey; }
    static unsigned Hash(Key key) { return HashInteger(static_cast<unsigned>(key)); }
};

template<typename TEntry, void* TEntry::*TKey>
struct PointerKeyTraits {
    using Entry = TEntry;
    using Key = void*;

    static void* Deleted() { return reinterpret_cast<void*>(std::numeric_limits<std::uintptr_t>::max()); }
    static bool IsEmpty(const Entry& entry) { return !(entry.*TKey); }
    static bool IsDeleted(const Entry& entry) { return entry.*TKey == Deleted(); }
    static bool Matches(const Entry& entry, Key key) { return entry.*TKey == key; }
    static void Store(Entry& entry, Key key) { entry.*TKey = key; }
    static void MarkDeleted(Entry& entry) { entry.*TKey = Deleted(); }
    static Key KeyOf(const Entry& entry) { return entry.*TKey; }
    static unsigned Hash(Key key) { return HashPointer(key); }
};

inline unsigned BestTableSize(unsigned keyCount) {
    constexpr unsigned MinimumTableSize = 8;
    constexpr unsigned MaxSmallTableCapacity = 1024;
    constexpr double MinLoad = 1.0 / 6;
    const auto maxLoad = [](unsigned size) { return size <= MaxSmallTableCapacity ? 0.75 : 0.5; };
    unsigned size = std::bit_ceil(keyCount);
    if (keyCount >= size * maxLoad(size)) size *= 2;
    if (keyCount >= size * ((maxLoad(size) + MinLoad) / 2 + maxLoad(size)) / 2) size *= 2;
    return std::max(size, MinimumTableSize);
}

template<typename TTraits>
HashTable<TTraits> CopyTable(const HashTable<TTraits>& other) {
    using Entry = typename TTraits::Entry;
    constexpr std::size_t MetadataCount = 4;
    HashTable<TTraits> copy;
    if (!other.KeyCount()) return copy;
    const unsigned size = BestTableSize(other.KeyCount());
    auto* const metadata = static_cast<unsigned*>(_ZN3WTF16fastZeroedMallocEm(MetadataCount * sizeof(unsigned) + size * sizeof(Entry)));
    metadata[2] = size - 1;
    metadata[3] = size;
    copy.table = reinterpret_cast<Entry*>(metadata + MetadataCount);
    other.ForEach([&copy](const Entry& entry) { *copy.Add(TTraits::KeyOf(entry)).entry = entry; });
    return copy;
}

}  // namespace NKWebKit::WtfAbi
