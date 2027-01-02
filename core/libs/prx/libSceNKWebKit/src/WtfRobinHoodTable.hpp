/* Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WTF/wtf/RobinHoodHashTable.h */
/*
 * Copyright (C) 2021 Apple Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1.  Redistributions of source code must retain the above copyright
 *     notice, this list of conditions and the following disclaimer.
 * 2.  Redistributions in binary form must reproduce the above copyright
 *     notice, this list of conditions and the following disclaimer in the
 *     documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. AND ITS CONTRIBUTORS ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
 * WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
 * DISCLAIMED. IN NO EVENT SHALL APPLE INC. OR ITS CONTRIBUTORS BE LIABLE FOR ANY
 * DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
 * (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
 * LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON
 * ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
 * SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */
/*
 * Copyright 2018 The Rust Project Developers.
 *
 * Permission is hereby granted, free of charge, to any
 * person obtaining a copy of this software and associated
 * documentation files (the "Software"), to deal in the
 * Software without restriction, including without
 * limitation the rights to use, copy, modify, merge,
 * publish, distribute, sublicense, and/or sell copies of
 * the Software, and to permit persons to whom the Software
 * is furnished to do so, subject to the following
 * conditions:
 *
 * The above copyright notice and this permission notice
 * shall be included in all copies or substantial portions
 * of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF
 * ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED
 * TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A
 * PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT
 * SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY
 * CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION
 * OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR
 * IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
 * DEALINGS IN THE SOFTWARE.
 */

#pragma once

#include "prx/libSceNKWebKit/src/WtfHashTable.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <utility>

namespace NKWebKit::WtfAbi {

template<typename TTraits>
struct RobinHoodTable {
    using Entry = typename TTraits::Entry;
    using Key = typename TTraits::Key;

    struct AddResult {
        Entry* entry;
        bool isNewEntry;
    };

    Entry* table;
    unsigned tableSize;
    unsigned keyCount;
    unsigned tableHash;
    bool willExpand;

    RobinHoodTable() : table(nullptr), tableSize(0), keyCount(0), tableHash(0), willExpand(false) {}
    RobinHoodTable(const RobinHoodTable&) = delete;
    RobinHoodTable& operator=(const RobinHoodTable&) = delete;
    ~RobinHoodTable() {
        Destroy();
    }

    Entry* Find(const Key& key) const {
        if (!table) return nullptr;
        const unsigned hash = TTraits::Hash(key) ^ tableHash;
        unsigned index = Wrapped(hash);
        for (unsigned distance = 0;; ++distance, index = Wrapped(index + 1)) {
            Entry& entry = table[index];
            if (TTraits::IsEmpty(entry)) return nullptr;
            const unsigned entryHash = HashOf(entry);
            if (distance > Distance(entryHash, index)) return nullptr;
            if (entryHash == hash && TTraits::Matches(entry, key)) return &entry;
        }
    }

    AddResult Add(const Key& key) {
        const unsigned keyHash = TTraits::Hash(key);
        if (ShouldExpand()) Rehash(tableSize ? tableSize * 2 : MinimumTableSize);
        const unsigned hash = keyHash ^ tableHash;
        unsigned index = Wrapped(hash);
        for (unsigned distance = 0;; ++distance, index = Wrapped(index + 1)) {
            Entry& entry = table[index];
            const bool isEmpty = TTraits::IsEmpty(entry);
            const unsigned entryHash = isEmpty ? 0 : HashOf(entry);
            if (!isEmpty && distance <= Distance(entryHash, index)) {
                if (entryHash == hash && TTraits::Matches(entry, key)) return {&entry, false};
                continue;
            }
            if (distance >= ProbeDistanceThreshold) willExpand = true;
            if (!isEmpty) {
                Entry displaced(std::move(entry));
                std::destroy_at(&entry);
                Place(std::move(displaced), Wrapped(index + 1), Distance(entryHash, index) + 1);
            }
            std::construct_at(&entry);
            TTraits::Store(entry, key);
            ++keyCount;
            return {&entry, true};
        }
    }

    void Remove(Entry* removed) {
        std::destroy_at(removed);
        MarkEmpty(*removed);
        --keyCount;
        unsigned hole = static_cast<unsigned>(removed - table);
        for (unsigned index = Wrapped(hole + 1);; index = Wrapped(index + 1)) {
            Entry& entry = table[index];
            if (TTraits::IsEmpty(entry) || !Distance(HashOf(entry), index)) break;
            std::construct_at(table + hole, std::move(entry));
            std::destroy_at(&entry);
            MarkEmpty(entry);
            hole = index;
        }
        if (std::uint64_t{keyCount} * MinLoad < tableSize && tableSize > MinimumTableSize) Rehash(tableSize / 2);
    }

    template<typename TFunction>
    void ForEach(TFunction function) const {
        for (unsigned index = 0; index < tableSize; ++index) {
            if (!TTraits::IsEmpty(table[index])) function(table[index]);
        }
    }

    void Destroy() {
        if (!table) return;
        ForEach([](Entry& entry) { std::destroy_at(&entry); });
        _ZN3WTF8fastFreeEPv(std::exchange(table, nullptr));
        tableSize = 0;
        keyCount = 0;
        tableHash = 0;
        willExpand = false;
    }

private:
    static constexpr unsigned MaxLoadNumerator = 9;
    static constexpr unsigned MaxLoadDenominator = 10;
    static constexpr unsigned MinLoad = 6;
    static constexpr unsigned MinimumTableSize = 8;
    static constexpr unsigned ProbeDistanceThreshold = 128;

    unsigned Wrapped(unsigned index) const {
        return index & (tableSize - 1);
    }

    unsigned HashOf(const Entry& entry) const {
        return TTraits::Hash(TTraits::KeyOf(entry)) ^ tableHash;
    }

    unsigned Distance(unsigned hash, unsigned index) const {
        return Wrapped(index + tableSize - Wrapped(hash));
    }

    bool ShouldExpand() const {
        const std::uint64_t used = keyCount;
        return used * MaxLoadDenominator >= std::uint64_t{tableSize} * MaxLoadNumerator || (willExpand && used * 2 >= tableSize);
    }

    static void MarkEmpty(Entry& entry) {
        std::memset(static_cast<void*>(&entry), 0, sizeof(entry));
    }

    void Place(Entry&& entry, unsigned index, unsigned distance) {
        for (;; ++distance, index = Wrapped(index + 1)) {
            Entry& present = table[index];
            if (TTraits::IsEmpty(present)) {
                std::construct_at(&present, std::move(entry));
                return;
            }
            const unsigned presentDistance = Distance(HashOf(present), index);
            if (distance > presentDistance) {
                std::swap(entry, present);
                distance = presentDistance;
            }
        }
    }

    void Rehash(unsigned newSize) {
        const std::size_t bytes = newSize * sizeof(Entry);
        void* const storage = _ZN3WTF10fastMallocEm(bytes);
        std::memset(storage, 0, bytes);
        Entry* const oldTable = std::exchange(table, static_cast<Entry*>(storage));
        const unsigned oldSize = std::exchange(tableSize, newSize);
        tableHash = HashPointer(table);
        willExpand = false;
        for (unsigned index = 0; index < oldSize; ++index) {
            Entry& entry = oldTable[index];
            if (TTraits::IsEmpty(entry)) continue;
            const unsigned desired = Wrapped(HashOf(entry));
            Place(std::move(entry), desired, 0);
            std::destroy_at(&entry);
        }
        _ZN3WTF8fastFreeEPv(oldTable);
    }
};

}  // namespace NKWebKit::WtfAbi
