// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/graphics/MIMETypeCache.h
/*
* Copyright (C) 2019 Apple Inc. All rights reserved.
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

#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/ContentTypeAbi.hpp"
#include "prx/libSceNKWebKit/src/MimeAbi.hpp"
#include "prx/libSceNKWebKit/src/WtfHashTable.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>

namespace NKWebKit::MimeTypeCacheAbi {

enum class SupportsType : std::uint8_t { IsNotSupported, IsSupported, MayBeSupported };

struct CachedResult {
    WtfAbi::String key;
    SupportsType value{SupportsType::IsNotSupported};
};

unsigned HashIgnoringCase(const WtfAbi::String& key);

template<typename TEntry>
struct CaseInsensitiveTraits {
    using Entry = TEntry;
    using Key = WtfAbi::String;

    static const WtfAbi::String& KeyOf(const WtfAbi::String& entry) { return entry; }
    static const WtfAbi::String& KeyOf(const CachedResult& entry) { return entry.key; }
    static WtfAbi::String& KeyOf(WtfAbi::String& entry) { return entry; }
    static WtfAbi::String& KeyOf(CachedResult& entry) { return entry.key; }
    static unsigned Hash(const Key& key) { return HashIgnoringCase(key); }
    static bool IsEmpty(const Entry& entry) { return !KeyOf(entry).impl; }
    static bool IsDeleted(const Entry& entry) { return reinterpret_cast<std::uintptr_t>(KeyOf(entry).impl) == ~std::uintptr_t{0}; }
    static bool Matches(const Entry& entry, const Key& key) { return _ZN3WTF22equalIgnoringASCIICaseEPKNS_10StringImplES2_(KeyOf(entry).impl, key.impl); }
    static void Store(Entry& entry, const Key& key) { KeyOf(entry) = key; }
};

unsigned BestTableSize(unsigned keyCount);
unsigned char* AllocateTable(unsigned tableSize, std::size_t entrySize);

template<typename TEntry>
class CaseInsensitiveTable : public WtfAbi::HashTable<CaseInsensitiveTraits<TEntry>, WtfAbi::ProgramProbe> {
    using Traits = CaseInsensitiveTraits<TEntry>;

public:
    CaseInsensitiveTable() = default;
    CaseInsensitiveTable(CaseInsensitiveTable&& other) noexcept { std::swap(this->table, other.table); }
    CaseInsensitiveTable(const CaseInsensitiveTable& other) {
        if (!other.KeyCount()) return;
        this->table = reinterpret_cast<TEntry*>(AllocateTable(BestTableSize(other.KeyCount()), sizeof(TEntry)));
        other.ForEach([this](const TEntry& entry) { *this->Add(Traits::KeyOf(entry)).entry = entry; });
    }
    CaseInsensitiveTable& operator=(CaseInsensitiveTable other) noexcept {
        std::swap(this->table, other.table);
        return *this;
    }
    ~CaseInsensitiveTable() { this->Destroy(); }
};

using TypeSet = CaseInsensitiveTable<WtfAbi::String>;
using ResultMap = CaseInsensitiveTable<CachedResult>;

class MimeTypeCache {
public:
    MimeTypeCache() = default;
    MimeTypeCache(const MimeTypeCache&) = default;
    MimeTypeCache& operator=(const MimeTypeCache&) = default;
    APS5_VABI virtual ~MimeTypeCache() noexcept(false) = default;

    virtual bool APS5_VABI IsAvailable() const { return true; }
    virtual SupportsType APS5_VABI CanDecodeType(const WtfAbi::String& mimeType);
    virtual TypeSet& APS5_VABI SupportedTypes();
    virtual bool APS5_VABI IsStaticContainerType(WtfAbi::StringView) { return false; }
    virtual bool APS5_VABI IsUnsupportedContainerType(const WtfAbi::String&) { return false; }
    virtual void APS5_VABI InitializeCache(TypeSet&) {}
    virtual bool APS5_VABI CanDecodeExtendedType(const WebCoreAbi::ContentType&) { return false; }

    static void operator delete(void* pointer) { _ZN3WTF8fastFreeEPv(pointer); }

    bool IsEmpty() const { return m_supportedTypes && !m_supportedTypes->KeyCount(); }
    SupportsType Decode(const WtfAbi::String& mimeType);
    bool SupportsContainerType(const WtfAbi::String& containerType);
    void AddSupportedTypes(std::span<const WtfAbi::String> types);

private:
    std::optional<TypeSet> m_supportedTypes;
    std::optional<ResultMap> m_cachedResults;
};

static_assert(sizeof(CachedResult) == 16);
static_assert(offsetof(CachedResult, value) == 8);
static_assert(sizeof(TypeSet) == 8);
static_assert(sizeof(std::optional<TypeSet>) == 16);
static_assert(sizeof(std::optional<ResultMap>) == 16);
static_assert(sizeof(MimeTypeCache) == sizeof(void*) + sizeof(std::optional<TypeSet>) + sizeof(std::optional<ResultMap>));

}  // namespace NKWebKit::MimeTypeCacheAbi
