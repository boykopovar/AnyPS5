#pragma once

#include "prx/libSceNKWebKit/src/WtfHashTable.hpp"

#include <cstdint>

namespace NKWebKit::WtfAbi {

template <typename TObject>
struct PointerSetTraits {
    struct Entry {
        TObject* object;
    };
    using Key = TObject*;

    static constexpr std::uintptr_t DeletedValue = ~std::uintptr_t{0};

    static unsigned Hash(const Key& key) { return HashPointer(key); }
    static bool IsEmpty(const Entry& entry) { return !entry.object; }
    static bool IsDeleted(const Entry& entry) { return reinterpret_cast<std::uintptr_t>(entry.object) == DeletedValue; }
    static bool Matches(const Entry& entry, const Key& key) { return entry.object == key; }
    static void Store(Entry& entry, const Key& key) { entry.object = key; }
    static const Key& KeyOf(const Entry& entry) { return entry.object; }
    static void MarkDeleted(Entry& entry) { entry.object = reinterpret_cast<TObject*>(DeletedValue); }
};

template <typename TObject>
using PointerSet = HashTable<PointerSetTraits<TObject>>;

}
