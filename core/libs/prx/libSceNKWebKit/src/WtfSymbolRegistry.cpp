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
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/include/WtfSymbolExports.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"

#include <cerrno>
#include <new>
#include <stdexcept>
#include <utility>

namespace {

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

void RequireWritable(void* destination, std::size_t size, const char* caller) {
    const ErrnoGuard saved;
    const GuestArena::HostWrite guard(destination, size);
    if (!guard.Open() || !GuestWritable_nid_no_patch(destination, size))
        GuestFault_nid_no_patch(caller);
}

NKWebKit::WtfAbi::SymbolRegistryKey KeyFor(NKWebKit::WtfAbi::StringImpl* uid, const char* caller) {
    const unsigned hashAndFlags = ReadGuest(&uid->hashAndFlags, caller);
    if (hashAndFlags & NKWebKit::WtfAbi::StringImplIsSymbol) return {uid, _ZNK3WTF10StringImpl14concurrentHashEv(uid)};
    const unsigned hash = hashAndFlags >> NKWebKit::WtfAbi::StringImplFlagCount;
    return {uid, hash ? hash : _ZNK3WTF10StringImpl12hashSlowCaseEv(uid)};
}

}

namespace NKWebKit::WtfAbi {

bool SymbolRegistryTraits::Matches(const Entry& entry, const Key& key) {
    return _ZN3WTF5equalEPKNS_10StringImplES2_(entry.impl, key.impl);
}

void RemoveRegisteredSymbol(RegisteredSymbolImpl* symbol) {
    SymbolRegistry* const registry = ReadGuest(&symbol->symbolRegistry, __func__);
    if (!registry) GuestFault_nid_no_patch(__func__);
    RequireWritable(registry, sizeof(*registry), __func__);
    HashTable<SymbolRegistryTraits>& table = registry->table;
    if (SymbolRegistryKey* entry = table.Find(KeyFor(symbol, __func__))) table.Remove(entry);
}

}  // namespace NKWebKit::WtfAbi

namespace {

using namespace NKWebKit::WtfAbi;

StringImpl* RequireImpl(StringImpl* rep) {
    if (!rep) throw std::invalid_argument("null WTF::StringImpl");
    return rep;
}

SymbolRegistry* RequireRegistry(SymbolRegistry* registry) {
    if (!registry) throw std::invalid_argument("null WTF::SymbolRegistry");
    return registry;
}

bool HoldsPrivateSymbols(const SymbolRegistry* registry, const char* caller) {
    return NKWebKit::ProgramWebKitVersion() != NKWebKit::WebKitVersion::V610 && ReadGuest(&registry->symbolType, caller) == SymbolRegistryType::PrivateSymbol;
}

bool HoldsReferences() {
    return NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V616;
}

StringImpl* OwnerOf(StringImpl* rep, unsigned hashAndFlags, const char* caller) {
    if ((hashAndFlags & StringImplOwnershipMask) != BufferSubstring) return rep;
    return ReadGuest(reinterpret_cast<StringImpl* const*>(reinterpret_cast<const unsigned char*>(rep) + sizeof(StringImpl)), caller);
}

template<typename TSymbol>
TSymbol* CreateSymbol(const StringImpl& characters, StringImpl* owner, unsigned flags, const char* caller) {
    auto* const symbol = static_cast<TSymbol*>(_ZN3WTF10fastMallocEm(sizeof(TSymbol)));
    if (!symbol) GuestFault_nid_no_patch(caller);
    TSymbol value{};
    value.refCount = 2;
    value.length = characters.length;
    value.data = characters.data;
    value.hashAndFlags = (characters.hashAndFlags & StringImplIs8Bit) | StringImplIsSymbol | BufferSubstring;
    value.owner = owner;
    value.hashForSymbolShiftedWithFlagCount = _ZN3WTF10SymbolImpl17nextHashForSymbolEv();
    value.flags = flags;
    WriteGuest(symbol, value, caller);
    return symbol;
}

template<typename TSymbol>
TSymbol* CreateSymbolFor(StringImpl* rep, unsigned flags, const char* caller) {
    const StringImpl header = ReadGuest(rep, caller);
    StringImpl* const owner = OwnerOf(rep, header.hashAndFlags, caller);
    if (!owner) GuestFault_nid_no_patch(caller);
    const unsigned nextRef = ReadGuest(&owner->refCount, caller) + 2;
    WriteGuest(&owner->refCount, nextRef, caller);
    return CreateSymbol<TSymbol>(header, owner, flags, caller);
}

void DestroyRegistry(SymbolRegistry* self, const char* caller) {
    RequireRegistry(self);
    RequireWritable(self, sizeof(*self), caller);
    const bool holdsReferences = HoldsReferences();
    self->table.ForEach([holdsReferences, caller](const SymbolRegistryKey& entry) {
        SymbolRegistry* const nullRegistry = nullptr;
        WriteGuest(&static_cast<RegisteredSymbolImpl*>(entry.impl)->symbolRegistry, nullRegistry, caller);
        if (holdsReferences) Release(entry.impl);
    });
    self->table.Destroy();
}

}

extern "C" {

String APS5_VABI _ZN3WTF10SymbolImpl16createNullSymbolEv() {
    StringImpl* empty = EmptyStringImpl();
    const StringImpl header = ReadGuest(empty, __func__);
    return String(CreateSymbol<SymbolImpl>(header, empty, SymbolIsNull, __func__));
}

String APS5_VABI _ZN3WTF10SymbolImpl6createERNS_10StringImplE(StringImpl* rep) {
    return String(CreateSymbolFor<SymbolImpl>(RequireImpl(rep), 0, __func__));
}

String APS5_VABI _ZN3WTF17PrivateSymbolImpl6createERNS_10StringImplE(StringImpl* rep) {
    return String(CreateSymbolFor<SymbolImpl>(RequireImpl(rep), SymbolIsPrivate, __func__));
}

String APS5_VABI _ZN3WTF14SymbolRegistry12symbolForKeyERKNS_6StringE(SymbolRegistry* self, const String* rep) {
    RequireRegistry(self);
    RequireWritable(self, sizeof(*self), __func__);
    if (!rep) GuestFault_nid_no_patch(__func__);
    StringImpl* const keyImpl = ReadGuest(&rep->impl, __func__);
    if (!keyImpl) GuestFault_nid_no_patch(__func__);
    const auto result = self->table.Add(KeyFor(keyImpl, __func__));
    if (!result.isNewEntry) {
        const unsigned nextRef = ReadGuest(&result.entry->impl->refCount, __func__) + 2;
        WriteGuest(&result.entry->impl->refCount, nextRef, __func__);
        return String(result.entry->impl);
    }
    const unsigned privacy = HoldsPrivateSymbols(self, __func__) ? SymbolIsPrivate : 0;
    auto* symbol = CreateSymbolFor<RegisteredSymbolImpl>(keyImpl, SymbolIsRegistered | privacy, __func__);
    WriteGuest(&symbol->symbolRegistry, self, __func__);
    if (HoldsReferences()) {
        const unsigned nextRef = ReadGuest(&symbol->refCount, __func__) + 2;
        WriteGuest(&symbol->refCount, nextRef, __func__);
    }
    *result.entry = KeyFor(symbol, __func__);
    return String(symbol);
}

void APS5_VABI _ZN3WTF14SymbolRegistryD1Ev(SymbolRegistry* self) {
    DestroyRegistry(self, __func__);
}

void APS5_VABI _ZN3WTF14SymbolRegistryD2Ev(SymbolRegistry* self) {
    DestroyRegistry(self, __func__);
}

}
