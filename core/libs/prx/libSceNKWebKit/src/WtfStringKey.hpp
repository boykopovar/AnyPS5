#pragma once

#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"

#include <cstdint>
#include <limits>
#include <stdexcept>

namespace NKWebKit::WtfAbi {

template<typename TEntry, String TEntry::*TName>
struct StringKeyTraits {
    using Entry = TEntry;
    using Key = String;

    static bool IsEmpty(const Entry& entry) { return !(entry.*TName).impl; }
    static bool IsDeleted(const Entry& entry) { return reinterpret_cast<std::uintptr_t>((entry.*TName).impl) == std::numeric_limits<std::uintptr_t>::max(); }
    static bool Matches(const Entry& entry, const Key& key) { return _ZN3WTF5equalEPKNS_10StringImplES2_((entry.*TName).impl, key.impl); }
    static void Store(Entry& entry, const Key& key) { entry.*TName = key; }
    static void MarkDeleted(Entry& entry) { (entry.*TName).impl = reinterpret_cast<StringImpl*>(std::numeric_limits<std::uintptr_t>::max()); }
    static const Key& KeyOf(const Entry& entry) { return entry.*TName; }
    static unsigned Hash(const Key& key) {
        constexpr unsigned HashFlagCount = 8;
        if (!key.impl) throw std::invalid_argument("null WTF::String key");
        const unsigned hash = key.impl->hashAndFlags >> HashFlagCount;
        return hash ? hash : _ZNK3WTF10StringImpl12hashSlowCaseEv(key.impl);
    }
};

}  // namespace NKWebKit::WtfAbi
