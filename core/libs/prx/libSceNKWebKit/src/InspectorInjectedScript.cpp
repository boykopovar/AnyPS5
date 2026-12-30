// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/JavaScriptCore/inspector/InjectedScriptBase.cpp
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/JavaScriptCore/inspector/InjectedScript.cpp
// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/JavaScriptCore/inspector/InjectedScriptModule.cpp
/*
 * Copyright (C) 2013 Apple Inc. All rights reserved.
 * Copyright (C) 2012 Google Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are
 * met:
 *
 *     * Redistributions of source code must retain the above copyright
 * notice, this list of conditions and the following disclaimer.
 *     * Redistributions in binary form must reproduce the above
 * copyright notice, this list of conditions and the following disclaimer
 * in the documentation and/or other materials provided with the
 * distribution.
 *     * Neither the name of Google Inc. nor the names of its
 * contributors may be used to endorse or promote products derived from
 * this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/JavaScriptCore/inspector/InjectedScriptHost.cpp
// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/JavaScriptCore/inspector/PerGlobalObjectWrapperWorld.cpp
/*
 * Copyright (C) 2013 Apple Inc. All rights reserved.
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

// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/JavaScriptCore/inspector/InjectedScriptManager.cpp
/*
 * Copyright (C) 2007-2021 Apple Inc. All rights reserved.
 * Copyright (C) 2008 Matt Lilek <webkit@mattlilek.com>
 * Copyright (C) 2012 Google Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 *
 * 1.  Redistributions of source code must retain the above copyright
 *     notice, this list of conditions and the following disclaimer.
 * 2.  Redistributions in binary form must reproduce the above copyright
 *     notice, this list of conditions and the following disclaimer in the
 *     documentation and/or other materials provided with the distribution.
 * 3.  Neither the name of Apple Inc. ("Apple") nor the names of
 *     its contributors may be used to endorse or promote products derived
 *     from this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE AND ITS CONTRIBUTORS "AS IS" AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
 * WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
 * DISCLAIMED. IN NO EVENT SHALL APPLE OR ITS CONTRIBUTORS BE LIABLE FOR ANY
 * DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
 * (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
 * LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND
 * ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
 * THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "prx/libSceNKWebKit/include/InspectorInjectedScriptExports.hpp"

#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/WtfJsonAccess.hpp"
#include "prx/libSceNKWebKit/src/WtfScalarKey.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"

#include <new>
#include <stdexcept>
#include <utility>

namespace {

using NKWebKit::InspectorAbi::GlobalObjectIdentifier;
using NKWebKit::InspectorAbi::IdentifiedInjectedScript;
using NKWebKit::InspectorAbi::InjectedScript;
using NKWebKit::InspectorAbi::InjectedScriptBase;
using NKWebKit::InspectorAbi::InjectedScriptBaseVtable;
using NKWebKit::InspectorAbi::InjectedScriptHost;
using NKWebKit::InspectorAbi::InjectedScriptHostRef;
using NKWebKit::InspectorAbi::InjectedScriptHostVtable;
using NKWebKit::InspectorAbi::InjectedScriptManager;
using NKWebKit::InspectorAbi::PerGlobalObjectWrapperWorld;
using NKWebKit::InspectorAbi::WrapperEntry;
using NKWebKit::WtfAbi::HashTable;
using NKWebKit::WtfAbi::IntegerKeyTraits;
using NKWebKit::WtfAbi::PointerKeyTraits;
using NKWebKit::WtfAbi::String;

using WrapperTable = HashTable<PointerKeyTraits<WrapperEntry, &WrapperEntry::globalObject>>;
using ScriptTable = HashTable<IntegerKeyTraits<IdentifiedInjectedScript, &IdentifiedInjectedScript::identifier>>;
using IdentifierTable = HashTable<PointerKeyTraits<GlobalObjectIdentifier, &GlobalObjectIdentifier::globalObject>>;

constexpr std::uint64_t JsUndefined = 0xa;

template<typename TObject>
TObject& Checked(TObject* object) {
    if (!object) throw std::invalid_argument("null Inspector injected script object");
    return *object;
}

template<typename TTable, typename TEntry>
void Clear(TEntry*& table) {
    TTable{std::exchange(table, nullptr)}.Destroy();
}

template<typename TSelf>
struct AbiVtable {
    std::ptrdiff_t offsetToTop;
    const void* typeInfo;
    TSelf functions;
};

struct InjectedScriptModuleVtable {
    InjectedScriptBaseVtable base;
    void (APS5_VABI *source)();
    void (APS5_VABI *host)();
};

template<typename TScript>
TScript& Known(TScript& script) {
    const bool isFilled = script.injectedScriptObject.slot || script.globalObject;
    if (isFilled && NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V616) NotImplemented_nid_no_patch("Inspector::InjectedScriptBase of WebKit 616");
    return script;
}

void Destroy(InjectedScriptBase& script) {
    Known(script);
    script.injectedScriptObject.Clear();
    script.name = String();
}

void APS5_VABI DestroyScript(InjectedScriptBase* self) {
    Destroy(Checked(self));
}

void APS5_VABI DeleteScript(InjectedScriptBase* self) {
    Destroy(Checked(self));
    _ZdlPvm_nid_postfix(self, sizeof(InjectedScriptBase));
}

const AbiVtable<InjectedScriptBaseVtable> ScriptBaseVtable = {0, nullptr, {&DestroyScript, &DeleteScript}};
const AbiVtable<InjectedScriptBaseVtable> ScriptVtable = {0, nullptr, {&DestroyScript, &DeleteScript}};
const AbiVtable<InjectedScriptModuleVtable> ModuleVtable = {0, nullptr, {{&DestroyScript, &_ZN9Inspector20InjectedScriptModuleD0Ev}, &__cxa_pure_virtual_nid_postfix, &__cxa_pure_virtual_nid_postfix}};

void Construct(InjectedScriptBase* self, const InjectedScriptBaseVtable& vtable, const String& name) {
    new (&Checked(self)) InjectedScriptBase{&vtable, name, {}, nullptr, nullptr};
}

void Copy(InjectedScriptBase* self, const InjectedScriptBaseVtable& vtable, const InjectedScriptBase& other) {
    Known(other);
    new (&Checked(self)) InjectedScriptBase{&vtable, other.name, other.injectedScriptObject, other.globalObject, other.environment};
}

void Assign(InjectedScriptBase& script, const InjectedScriptBase& other) {
    Known(script);
    Known(other);
    script.name = other.name;
    script.injectedScriptObject = other.injectedScriptObject;
    script.globalObject = other.globalObject;
    script.environment = other.environment;
}

void Destroy(InjectedScriptHost& host) {
    host.savedResultAlias.Reset();
    Clear<WrapperTable>(host.wrappers.wrappers);
}

void APS5_VABI DestroyHost(InjectedScriptHost* self) {
    Destroy(Checked(self));
}

void APS5_VABI DeleteHost(InjectedScriptHost* self) {
    Destroy(Checked(self));
    _ZN3WTF8fastFreeEPv(self);
}

const AbiVtable<InjectedScriptHostVtable> HostVtable = {
    0, nullptr,
    {&DestroyHost, &DeleteHost,
     [](InjectedScriptHost*, void*, std::uint64_t) APS5_VABI { return JsUndefined; },
     [](InjectedScriptHost*, void*, void*, std::uint64_t) APS5_VABI { return std::uint64_t{0}; },
     [](InjectedScriptHost*, void*, std::uint64_t) APS5_VABI { return false; }}};

void Construct(InjectedScriptHost* self) {
    new (&Checked(self)) InjectedScriptHost{&HostVtable.functions, 1, {}, {}};
}

void ReleaseHost(InjectedScriptHost* host) {
    if (host && !--host->refCount) host->vtable->deletingDestructor(host);
}

void Destroy(InjectedScriptManager& manager) {
    ReleaseHost(std::exchange(manager.injectedScriptHost, nullptr));
    Clear<IdentifierTable>(manager.identifiers);
    Clear<ScriptTable>(manager.injectedScripts);
}

}  // namespace

namespace NKWebKit::InspectorAbi {

bool HasInjectedScripts(const InjectedScriptManager& manager) {
    return ScriptTable{manager.injectedScripts}.KeyCount();
}

bool CanUseInjectedScript(const InjectedScriptManager& manager, void* globalObject) {
    if (const GlobalObjectIdentifier* known = IdentifierTable{manager.identifiers}.Find(globalObject)) {
        if (const IdentifiedInjectedScript* entry = ScriptTable{manager.injectedScripts}.Find(known->identifier)) return static_cast<bool>(Known(entry->script).injectedScriptObject);
    }
    return manager.environment->vtable->canAccessInspectedScriptState(manager.environment, globalObject);
}

InjectedScriptHostRef::~InjectedScriptHostRef() {
    ReleaseHost(ptr);
}

}  // namespace NKWebKit::InspectorAbi

extern "C" {

void APS5_VABI _ZN9Inspector18InjectedScriptBaseC2ERKN3WTF6StringE(InjectedScriptBase* self, const String& name) {
    Construct(self, ScriptBaseVtable.functions, name);
}

void APS5_VABI _ZN9Inspector18InjectedScriptBaseC1ERKN3WTF6StringE(InjectedScriptBase* self, const String& name) {
    Construct(self, ScriptBaseVtable.functions, name);
}

void APS5_VABI _ZN9Inspector18InjectedScriptBaseC2ERKS0_(InjectedScriptBase* self, const InjectedScriptBase& other) {
    Copy(self, ScriptBaseVtable.functions, other);
}

void APS5_VABI _ZN9Inspector18InjectedScriptBaseC1ERKS0_(InjectedScriptBase* self, const InjectedScriptBase& other) {
    Copy(self, ScriptBaseVtable.functions, other);
}

InjectedScriptBase& APS5_VABI _ZN9Inspector18InjectedScriptBaseaSERKS0_(InjectedScriptBase* self, const InjectedScriptBase& other) {
    Assign(Checked(self), other);
    return *self;
}

void APS5_VABI _ZN9Inspector18InjectedScriptBaseD0Ev(InjectedScriptBase* self) {
    DeleteScript(self);
}

void APS5_VABI _ZN9Inspector18InjectedScriptBaseD1Ev(InjectedScriptBase* self) {
    DestroyScript(self);
}

void APS5_VABI _ZN9Inspector18InjectedScriptBaseD2Ev(InjectedScriptBase* self) {
    DestroyScript(self);
}

bool APS5_VABI _ZNK9Inspector18InjectedScriptBase10hasNoValueEv(const InjectedScriptBase* self) {
    return !Known(Checked(self)).injectedScriptObject;
}

bool APS5_VABI _ZNK9Inspector18InjectedScriptBase31hasAccessToInspectedScriptStateEv(const InjectedScriptBase* self) {
    const InjectedScriptBase& script = Known(Checked(self));
    return script.environment && script.environment->vtable->canAccessInspectedScriptState(script.environment, script.globalObject);
}

void APS5_VABI _ZN9Inspector14InjectedScriptC2Ev(InjectedScript* self) {
    Construct(self, ScriptVtable.functions, NKWebKit::JsonAbi::MakeString({"InjectedScript"}));
}

void APS5_VABI _ZN9Inspector14InjectedScriptC1Ev(InjectedScript* self) {
    _ZN9Inspector14InjectedScriptC2Ev(self);
}

void APS5_VABI _ZN9Inspector14InjectedScriptC2ERKS0_(InjectedScript* self, const InjectedScript& other) {
    Copy(self, ScriptVtable.functions, other);
}

void APS5_VABI _ZN9Inspector14InjectedScriptC1ERKS0_(InjectedScript* self, const InjectedScript& other) {
    Copy(self, ScriptVtable.functions, other);
}

InjectedScript& APS5_VABI _ZN9Inspector14InjectedScriptaSERKS0_(InjectedScript* self, const InjectedScript& other) {
    Assign(Checked(self), other);
    return *self;
}

void APS5_VABI _ZN9Inspector14InjectedScriptD0Ev(InjectedScript* self) {
    DeleteScript(self);
}

void APS5_VABI _ZN9Inspector14InjectedScriptD1Ev(InjectedScript* self) {
    DestroyScript(self);
}

void APS5_VABI _ZN9Inspector14InjectedScriptD2Ev(InjectedScript* self) {
    DestroyScript(self);
}

void APS5_VABI _ZN9Inspector20InjectedScriptModuleC2ERKN3WTF6StringE(InjectedScriptBase* self, const String& name) {
    Construct(self, ModuleVtable.functions.base, name);
}

void APS5_VABI _ZN9Inspector20InjectedScriptModuleC2ERKS0_(InjectedScriptBase* self, const InjectedScriptBase& other) {
    Copy(self, ModuleVtable.functions.base, other);
}

void APS5_VABI _ZN9Inspector20InjectedScriptModuleD0Ev(InjectedScriptBase*) {
    GuestFault_nid_no_patch(__func__);
}

void APS5_VABI _ZN9Inspector27PerGlobalObjectWrapperWorldC2Ev(PerGlobalObjectWrapperWorld* self) {
    Checked(self).wrappers = nullptr;
}

void APS5_VABI _ZN9Inspector27PerGlobalObjectWrapperWorldC1Ev(PerGlobalObjectWrapperWorld* self) {
    Checked(self).wrappers = nullptr;
}

void APS5_VABI _ZN9Inspector27PerGlobalObjectWrapperWorldC2ERKS0_(PerGlobalObjectWrapperWorld* self, const PerGlobalObjectWrapperWorld& other) {
    Checked(self).wrappers = CopyTable(WrapperTable{other.wrappers}).table;
}

void APS5_VABI _ZN9Inspector27PerGlobalObjectWrapperWorldC1ERKS0_(PerGlobalObjectWrapperWorld* self, const PerGlobalObjectWrapperWorld& other) {
    Checked(self).wrappers = CopyTable(WrapperTable{other.wrappers}).table;
}

PerGlobalObjectWrapperWorld& APS5_VABI _ZN9Inspector27PerGlobalObjectWrapperWorldaSERKS0_(PerGlobalObjectWrapperWorld* self, const PerGlobalObjectWrapperWorld& other) {
    WrapperTable previous{std::exchange(Checked(self).wrappers, CopyTable(WrapperTable{other.wrappers}).table)};
    previous.Destroy();
    return *self;
}

void APS5_VABI _ZN9Inspector27PerGlobalObjectWrapperWorldD2Ev(PerGlobalObjectWrapperWorld* self) {
    Clear<WrapperTable>(Checked(self).wrappers);
}

void APS5_VABI _ZN9Inspector27PerGlobalObjectWrapperWorldD1Ev(PerGlobalObjectWrapperWorld* self) {
    Clear<WrapperTable>(Checked(self).wrappers);
}

void APS5_VABI _ZN9Inspector27PerGlobalObjectWrapperWorld16clearAllWrappersEv(PerGlobalObjectWrapperWorld* self) {
    Clear<WrapperTable>(Checked(self).wrappers);
}

std::uint64_t APS5_VABI _ZN9Inspector27PerGlobalObjectWrapperWorld10getWrapperEPN3JSC14JSGlobalObjectE(PerGlobalObjectWrapperWorld* self, void* globalObject) {
    const WrapperEntry* entry = WrapperTable{Checked(self).wrappers}.Find(globalObject);
    return entry ? entry->wrapper.Get() : 0;
}

void APS5_VABI _ZN9Inspector18InjectedScriptHostC2Ev(InjectedScriptHost* self) {
    Construct(self);
}

void APS5_VABI _ZN9Inspector18InjectedScriptHostC1Ev(InjectedScriptHost* self) {
    Construct(self);
}

InjectedScriptHostRef APS5_VABI _ZN9Inspector18InjectedScriptHost6createEv() {
    auto* host = static_cast<InjectedScriptHost*>(_ZN3WTF10fastMallocEm(sizeof(InjectedScriptHost)));
    Construct(host);
    return InjectedScriptHostRef(host);
}

void APS5_VABI _ZN9Inspector18InjectedScriptHostD0Ev(InjectedScriptHost* self) {
    DeleteHost(self);
}

void APS5_VABI _ZN9Inspector18InjectedScriptHostD1Ev(InjectedScriptHost* self) {
    DestroyHost(self);
}

void APS5_VABI _ZN9Inspector18InjectedScriptHostD2Ev(InjectedScriptHost* self) {
    DestroyHost(self);
}

void APS5_VABI _ZN9Inspector18InjectedScriptHost16clearAllWrappersEv(InjectedScriptHost* self) {
    Clear<WrapperTable>(Checked(self).wrappers.wrappers);
}

void APS5_VABI _ZN9Inspector21InjectedScriptManagerD2Ev(InjectedScriptManager* self) {
    Destroy(Checked(self));
}

void APS5_VABI _ZN9Inspector21InjectedScriptManagerD1Ev(InjectedScriptManager* self) {
    Destroy(Checked(self));
}

void APS5_VABI _ZN9Inspector21InjectedScriptManagerD0Ev(InjectedScriptManager* self) {
    Destroy(Checked(self));
    _ZN3WTF8fastFreeEPv(self);
}

void APS5_VABI _ZN9Inspector21InjectedScriptManager10disconnectEv(InjectedScriptManager* self) {
    Checked(self).vtable->discardInjectedScripts(self);
}

void APS5_VABI _ZN9Inspector21InjectedScriptManager22discardInjectedScriptsEv(InjectedScriptManager* self) {
    InjectedScriptManager& manager = Checked(self);
    Clear<WrapperTable>(manager.injectedScriptHost->wrappers.wrappers);
    Clear<ScriptTable>(manager.injectedScripts);
    Clear<IdentifierTable>(manager.identifiers);
}

int APS5_VABI _ZN9Inspector21InjectedScriptManager19injectedScriptIdForEPN3JSC14JSGlobalObjectE(InjectedScriptManager* self, void* globalObject) {
    InjectedScriptManager& manager = Checked(self);
    Checked(static_cast<unsigned char*>(globalObject));
    IdentifierTable table{manager.identifiers};
    const auto [entry, isNewEntry] = table.Add(globalObject);
    if (isNewEntry) entry->identifier = manager.nextInjectedScriptId++;
    manager.identifiers = table.table;
    return entry->identifier;
}

}
