// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WTF/wtf/text/SymbolRegistry.cpp
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WTF/wtf/text/SymbolRegistry.h
/*
 * Copyright (C) 2015 Yusuke Suzuki <utatane.tea@gmail.com>.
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

// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WTF/wtf/text/SymbolImpl.cpp
/*
 * Copyright (C) 2016 Yusuke Suzuki <utatane.tea@gmail.com>.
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
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/include/WtfSymbolExports.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"

#include <new>
#include <stdexcept>
#include <utility>

namespace NKWebKit::WtfAbi {

bool SymbolRegistryTraits::Matches(const Entry& entry, const Key& key) {
    return _ZN3WTF5equalEPKNS_10StringImplES2_(entry.impl, key.impl);
}

namespace {

SymbolRegistryKey KeyFor(StringImpl* uid) {
    if (uid->hashAndFlags & StringImplIsSymbol) return {uid, _ZNK3WTF10StringImpl14concurrentHashEv(uid)};
    const unsigned hash = uid->hashAndFlags >> StringImplFlagCount;
    return {uid, hash ? hash : _ZNK3WTF10StringImpl12hashSlowCaseEv(uid)};
}

}

void RemoveRegisteredSymbol(RegisteredSymbolImpl* symbol) {
    HashTable<SymbolRegistryTraits>& table = symbol->symbolRegistry->table;
    if (SymbolRegistryKey* entry = table.Find(KeyFor(symbol))) table.Remove(entry);
}

}  // namespace NKWebKit::WtfAbi

namespace {

using namespace NKWebKit::WtfAbi;

StringImpl& Checked(StringImpl* rep) {
    if (!rep) throw std::invalid_argument("null WTF::StringImpl");
    return *rep;
}

SymbolRegistry& Checked(SymbolRegistry* registry) {
    if (!registry) throw std::invalid_argument("null WTF::SymbolRegistry");
    return *registry;
}

bool HoldsPrivateSymbols(const SymbolRegistry& registry) {
    return NKWebKit::ProgramWebKitVersion() != NKWebKit::WebKitVersion::V610 && registry.symbolType == SymbolRegistryType::PrivateSymbol;
}

bool HoldsReferences() {
    return NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V616;
}

StringImpl* OwnerOf(StringImpl& rep) {
    if ((rep.hashAndFlags & StringImplOwnershipMask) != BufferSubstring) return &rep;
    return *reinterpret_cast<StringImpl**>(reinterpret_cast<unsigned char*>(&rep) + sizeof(StringImpl));
}

template<typename TSymbol>
TSymbol* CreateSymbol(const StringImpl& characters, StringImpl* owner, unsigned flags) {
    auto* symbol = new (_ZN3WTF10fastMallocEm(sizeof(TSymbol))) TSymbol{};
    symbol->refCount = 2;
    symbol->length = characters.length;
    symbol->data = characters.data;
    symbol->hashAndFlags = (characters.hashAndFlags & StringImplIs8Bit) | StringImplIsSymbol | BufferSubstring;
    symbol->owner = owner;
    symbol->hashForSymbolShiftedWithFlagCount = _ZN3WTF10SymbolImpl17nextHashForSymbolEv();
    symbol->flags = flags;
    return symbol;
}

template<typename TSymbol>
TSymbol* CreateSymbolFor(StringImpl& rep, unsigned flags) {
    StringImpl* owner = OwnerOf(rep);
    owner->refCount += 2;
    return CreateSymbol<TSymbol>(rep, owner, flags);
}

void DestroyRegistry(SymbolRegistry* self) {
    SymbolRegistry& registry = Checked(self);
    const bool holdsReferences = HoldsReferences();
    registry.table.ForEach([holdsReferences](const SymbolRegistryKey& entry) {
        static_cast<RegisteredSymbolImpl*>(entry.impl)->symbolRegistry = nullptr;
        if (holdsReferences) Release(entry.impl);
    });
    registry.table.Destroy();
}

}

extern "C" {

String APS5_VABI _ZN3WTF10SymbolImpl16createNullSymbolEv() {
    StringImpl* empty = EmptyStringImpl();
    return String(CreateSymbol<SymbolImpl>(*empty, empty, SymbolIsNull));
}

String APS5_VABI _ZN3WTF10SymbolImpl6createERNS_10StringImplE(StringImpl* rep) {
    return String(CreateSymbolFor<SymbolImpl>(Checked(rep), 0));
}

String APS5_VABI _ZN3WTF17PrivateSymbolImpl6createERNS_10StringImplE(StringImpl* rep) {
    return String(CreateSymbolFor<SymbolImpl>(Checked(rep), SymbolIsPrivate));
}

String APS5_VABI _ZN3WTF14SymbolRegistry12symbolForKeyERKNS_6StringE(SymbolRegistry* self, const String* rep) {
    SymbolRegistry& registry = Checked(self);
    if (!rep || !rep->impl) GuestFault_nid_no_patch(__func__);
    const auto result = registry.table.Add(KeyFor(rep->impl));
    if (!result.isNewEntry) {
        result.entry->impl->refCount += 2;
        return String(result.entry->impl);
    }
    const unsigned privacy = HoldsPrivateSymbols(registry) ? SymbolIsPrivate : 0;
    auto* symbol = CreateSymbolFor<RegisteredSymbolImpl>(*rep->impl, SymbolIsRegistered | privacy);
    symbol->symbolRegistry = &registry;
    if (HoldsReferences()) symbol->refCount += 2;
    *result.entry = KeyFor(symbol);
    return String(symbol);
}

void APS5_VABI _ZN3WTF14SymbolRegistryD1Ev(SymbolRegistry* self) {
    DestroyRegistry(self);
}

void APS5_VABI _ZN3WTF14SymbolRegistryD2Ev(SymbolRegistry* self) {
    DestroyRegistry(self);
}

}
