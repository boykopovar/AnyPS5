#pragma once

#include "prx/libSceNKWebKit/src/UserGestureIndicatorAbi.hpp"
#include "prx/libSceNKWebKit/src/WtfHashTable.hpp"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace NKWebKit::WebCoreAbi {

void ReleaseWeakImpl(DefaultWeakPtrImpl* impl);
DefaultWeakPtrImpl* EnsureWeakImpl(DefaultWeakPtrImpl*& factory, void* object);

struct WeakPointerSetTraits {
    struct Entry {
        DefaultWeakPtrImpl* impl{};

        Entry() = default;
        Entry(Entry&& other) noexcept : impl(std::exchange(other.impl, nullptr)) {}
        Entry& operator=(Entry&&) = delete;
        ~Entry() { ReleaseWeakImpl(impl); }
    };
    using Key = DefaultWeakPtrImpl*;

    static constexpr std::uintptr_t DeletedValue = ~std::uintptr_t{0};

    static unsigned Hash(const Key& key) { return WtfAbi::HashPointer(key); }
    static bool IsEmpty(const Entry& entry) { return !entry.impl; }
    static bool IsDeleted(const Entry& entry) { return reinterpret_cast<std::uintptr_t>(entry.impl) == DeletedValue; }
    static bool Matches(const Entry& entry, const Key& key) { return entry.impl == key; }
    static void Store(Entry& entry, const Key& key);
    static const Key& KeyOf(const Entry& entry) { return entry.impl; }
    static void MarkDeleted(Entry& entry) { entry.impl = reinterpret_cast<DefaultWeakPtrImpl*>(DeletedValue); }
};

struct WeakPointerSet {
    WtfAbi::HashTable<WeakPointerSetTraits> set{};

    WeakPointerSet() = default;
    WeakPointerSet(const WeakPointerSet&) = delete;
    WeakPointerSet& operator=(const WeakPointerSet&) = delete;
    ~WeakPointerSet() { set.Destroy(); }

    void Add(DefaultWeakPtrImpl& impl);
    bool Remove(DefaultWeakPtrImpl* impl);
};

static_assert(sizeof(WeakPointerSetTraits::Entry) == 8);
static_assert(sizeof(WeakPointerSet) == 8);

}
