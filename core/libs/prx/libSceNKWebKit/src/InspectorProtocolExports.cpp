// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/JavaScriptCore/inspector/scripts/codegen/generate_cpp_backend_dispatcher_implementation.py
/*
 * Copyright (c) 2014-2018 Apple Inc. All rights reserved.
 * Copyright (c) 2014 University of Washington. All rights reserved.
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

#include "prx/libSceNKWebKit/include/InspectorProtocolExports.hpp"

#include "prx/libSceNKWebKit/include/InspectorBackendDispatcherExports.hpp"
#include "prx/libSceNKWebKit/include/JsonExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/InspectorProtocolDomains.hpp"
#include "prx/libSceNKWebKit/src/WtfJsonAccess.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"

#include <algorithm>
#include <cstddef>
#include <stdexcept>

using namespace NKWebKit::InspectorAbi;

namespace {

using NKWebKit::JsonAbi::MakeString;
using NKWebKit::JsonAbi::Object;
using NKWebKit::JsonAbi::Ref;
using NKWebKit::JsonAbi::SetValue;
using NKWebKit::WtfAbi::String;

template<typename T>
T& Checked(T* self) {
    if (!self) throw std::invalid_argument("null Inspector protocol dispatcher");
    return *self;
}

template<typename TFunction>
const void* Slot(TFunction function) {
    return reinterpret_cast<const void*>(function);
}

template<std::size_t TCount>
struct HandlerTable {
    std::ptrdiff_t offsetToTop{0};
    const void* typeInfo{nullptr};
    const void* slots[TCount + 2];
    HandlerTable() {
        std::fill(slots, slots + TCount, Slot(&__cxa_pure_virtual_nid_postfix));
        slots[TCount] = Slot(&HandlerCompleteDestructor);
        slots[TCount + 1] = Slot(&HandlerDeletingDestructor);
    }

    static void APS5_VABI HandlerCompleteDestructor(BackendDispatcherHandler*) {}
    static void APS5_VABI HandlerDeletingDestructor(BackendDispatcherHandler*) { GuestFault_nid_no_patch("Inspector::BackendDispatcherHandler"); }
};

struct DispatcherTable {
    std::ptrdiff_t offsetToTop;
    const void* typeInfo;
    SupplementalBackendDispatcherVtable functions;
};

void APS5_VABI DeleteDispatcher(SupplementalBackendDispatcher* self) {
    _ZN9Inspector29SupplementalBackendDispatcherD2Ev(self);
    _ZN3WTF8fastFreeEPv(self);
}

template<const Domain& TDomain>
void APS5_VABI Dispatch(SupplementalBackendDispatcher* self, std::int64_t requestId, const String& method, Ref<Object>&& message) {
    DispatchCommand(TDomain, static_cast<DomainBackendDispatcher&>(Checked(self)), requestId, method, std::move(message));
}

template<const Domain& TDomain>
const DispatcherTable DomainTable = {0, nullptr, {&_ZN9Inspector29SupplementalBackendDispatcherD2Ev, &DeleteDispatcher, &Dispatch<TDomain>}};

template<const Domain& TDomain>
const HandlerTable<TDomain.commands.size()> DomainHandlerTable;

template<const Domain& TDomain>
void Construct(DomainBackendDispatcher* self, BackendDispatcher& backendDispatcher, void* agent) {
    DomainBackendDispatcher& dispatcher = Checked(self);
    _ZN9Inspector29SupplementalBackendDispatcherC2ERNS_17BackendDispatcherE(&dispatcher, backendDispatcher);
    dispatcher.vtable = &DomainTable<TDomain>.functions;
    dispatcher.agent = agent;
    _ZN9Inspector17BackendDispatcher27registerDispatcherForDomainERKN3WTF6StringEPNS_29SupplementalBackendDispatcherE(&backendDispatcher, MakeString({TDomain.name}), &dispatcher);
}

template<const Domain& TDomain>
DomainBackendDispatcherRef Create(BackendDispatcher& backendDispatcher, void* agent) {
    auto* dispatcher = static_cast<DomainBackendDispatcher*>(_ZN3WTF10fastMallocEm(sizeof(DomainBackendDispatcher)));
    Construct<TDomain>(dispatcher, backendDispatcher, agent);
    return DomainBackendDispatcherRef(dispatcher);
}

template<const Domain& TDomain>
void ConstructHandler(BackendDispatcherHandler* self) {
    Checked(self).vtable = DomainHandlerTable<TDomain>.slots;
}

}  // namespace

extern "C" {

DomainBackendDispatcherRef APS5_VABI _ZN9Inspector26AnimationBackendDispatcher6createERNS_17BackendDispatcherEPNS_33AnimationBackendDispatcherHandlerE(BackendDispatcher& backendDispatcher, void* agent) {
    return Create<Protocol::Animation>(backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector26AnimationBackendDispatcherC1ERNS_17BackendDispatcherEPNS_33AnimationBackendDispatcherHandlerE(DomainBackendDispatcher* self, BackendDispatcher& backendDispatcher, void* agent) {
    Construct<Protocol::Animation>(self, backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector26AnimationBackendDispatcherC2ERNS_17BackendDispatcherEPNS_33AnimationBackendDispatcherHandlerE(DomainBackendDispatcher* self, BackendDispatcher& backendDispatcher, void* agent) {
    Construct<Protocol::Animation>(self, backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector26AnimationBackendDispatcherD0Ev(SupplementalBackendDispatcher* self) {
    DeleteDispatcher(self);
}

void APS5_VABI _ZN9Inspector33AnimationBackendDispatcherHandlerC2ERKS0_(BackendDispatcherHandler* self, const BackendDispatcherHandler&) {
    ConstructHandler<Protocol::Animation>(self);
}

void APS5_VABI _ZN9Inspector33AnimationBackendDispatcherHandlerC2Ev(BackendDispatcherHandler* self) {
    ConstructHandler<Protocol::Animation>(self);
}

void APS5_VABI _ZN9Inspector33AnimationBackendDispatcherHandlerD0Ev(BackendDispatcherHandler*) {
    GuestFault_nid_no_patch(__func__);
}

DomainBackendDispatcherRef APS5_VABI _ZN9Inspector33ApplicationCacheBackendDispatcher6createERNS_17BackendDispatcherEPNS_40ApplicationCacheBackendDispatcherHandlerE(BackendDispatcher& backendDispatcher, void* agent) {
    return Create<Protocol::ApplicationCache>(backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector33ApplicationCacheBackendDispatcherC1ERNS_17BackendDispatcherEPNS_40ApplicationCacheBackendDispatcherHandlerE(DomainBackendDispatcher* self, BackendDispatcher& backendDispatcher, void* agent) {
    Construct<Protocol::ApplicationCache>(self, backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector33ApplicationCacheBackendDispatcherC2ERNS_17BackendDispatcherEPNS_40ApplicationCacheBackendDispatcherHandlerE(DomainBackendDispatcher* self, BackendDispatcher& backendDispatcher, void* agent) {
    Construct<Protocol::ApplicationCache>(self, backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector33ApplicationCacheBackendDispatcherD0Ev(SupplementalBackendDispatcher* self) {
    DeleteDispatcher(self);
}

void APS5_VABI _ZN9Inspector40ApplicationCacheBackendDispatcherHandlerC2ERKS0_(BackendDispatcherHandler* self, const BackendDispatcherHandler&) {
    ConstructHandler<Protocol::ApplicationCache>(self);
}

void APS5_VABI _ZN9Inspector40ApplicationCacheBackendDispatcherHandlerC2Ev(BackendDispatcherHandler* self) {
    ConstructHandler<Protocol::ApplicationCache>(self);
}

void APS5_VABI _ZN9Inspector40ApplicationCacheBackendDispatcherHandlerD0Ev(BackendDispatcherHandler*) {
    GuestFault_nid_no_patch(__func__);
}

DomainBackendDispatcherRef APS5_VABI _ZN9Inspector22AuditBackendDispatcher6createERNS_17BackendDispatcherEPNS_29AuditBackendDispatcherHandlerE(BackendDispatcher& backendDispatcher, void* agent) {
    return Create<Protocol::Audit>(backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector22AuditBackendDispatcherC1ERNS_17BackendDispatcherEPNS_29AuditBackendDispatcherHandlerE(DomainBackendDispatcher* self, BackendDispatcher& backendDispatcher, void* agent) {
    Construct<Protocol::Audit>(self, backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector22AuditBackendDispatcherC2ERNS_17BackendDispatcherEPNS_29AuditBackendDispatcherHandlerE(DomainBackendDispatcher* self, BackendDispatcher& backendDispatcher, void* agent) {
    Construct<Protocol::Audit>(self, backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector22AuditBackendDispatcherD0Ev(SupplementalBackendDispatcher* self) {
    DeleteDispatcher(self);
}

void APS5_VABI _ZN9Inspector29AuditBackendDispatcherHandlerC2ERKS0_(BackendDispatcherHandler* self, const BackendDispatcherHandler&) {
    ConstructHandler<Protocol::Audit>(self);
}

void APS5_VABI _ZN9Inspector29AuditBackendDispatcherHandlerC2Ev(BackendDispatcherHandler* self) {
    ConstructHandler<Protocol::Audit>(self);
}

void APS5_VABI _ZN9Inspector29AuditBackendDispatcherHandlerD0Ev(BackendDispatcherHandler*) {
    GuestFault_nid_no_patch(__func__);
}

DomainBackendDispatcherRef APS5_VABI _ZN9Inspector24BrowserBackendDispatcher6createERNS_17BackendDispatcherEPNS_31BrowserBackendDispatcherHandlerE(BackendDispatcher& backendDispatcher, void* agent) {
    return Create<Protocol::Browser>(backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector24BrowserBackendDispatcherC1ERNS_17BackendDispatcherEPNS_31BrowserBackendDispatcherHandlerE(DomainBackendDispatcher* self, BackendDispatcher& backendDispatcher, void* agent) {
    Construct<Protocol::Browser>(self, backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector24BrowserBackendDispatcherC2ERNS_17BackendDispatcherEPNS_31BrowserBackendDispatcherHandlerE(DomainBackendDispatcher* self, BackendDispatcher& backendDispatcher, void* agent) {
    Construct<Protocol::Browser>(self, backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector24BrowserBackendDispatcherD0Ev(SupplementalBackendDispatcher* self) {
    DeleteDispatcher(self);
}

void APS5_VABI _ZN9Inspector31BrowserBackendDispatcherHandlerC2ERKS0_(BackendDispatcherHandler* self, const BackendDispatcherHandler&) {
    ConstructHandler<Protocol::Browser>(self);
}

void APS5_VABI _ZN9Inspector31BrowserBackendDispatcherHandlerC2Ev(BackendDispatcherHandler* self) {
    ConstructHandler<Protocol::Browser>(self);
}

void APS5_VABI _ZN9Inspector31BrowserBackendDispatcherHandlerD0Ev(BackendDispatcherHandler*) {
    GuestFault_nid_no_patch(__func__);
}

DomainBackendDispatcherRef APS5_VABI _ZN9Inspector20CSSBackendDispatcher6createERNS_17BackendDispatcherEPNS_27CSSBackendDispatcherHandlerE(BackendDispatcher& backendDispatcher, void* agent) {
    return Create<Protocol::CSS>(backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector20CSSBackendDispatcherC1ERNS_17BackendDispatcherEPNS_27CSSBackendDispatcherHandlerE(DomainBackendDispatcher* self, BackendDispatcher& backendDispatcher, void* agent) {
    Construct<Protocol::CSS>(self, backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector20CSSBackendDispatcherC2ERNS_17BackendDispatcherEPNS_27CSSBackendDispatcherHandlerE(DomainBackendDispatcher* self, BackendDispatcher& backendDispatcher, void* agent) {
    Construct<Protocol::CSS>(self, backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector20CSSBackendDispatcherD0Ev(SupplementalBackendDispatcher* self) {
    DeleteDispatcher(self);
}

void APS5_VABI _ZN9Inspector27CSSBackendDispatcherHandlerC2ERKS0_(BackendDispatcherHandler* self, const BackendDispatcherHandler&) {
    ConstructHandler<Protocol::CSS>(self);
}

void APS5_VABI _ZN9Inspector27CSSBackendDispatcherHandlerC2Ev(BackendDispatcherHandler* self) {
    ConstructHandler<Protocol::CSS>(self);
}

void APS5_VABI _ZN9Inspector27CSSBackendDispatcherHandlerD0Ev(BackendDispatcherHandler*) {
    GuestFault_nid_no_patch(__func__);
}

DomainBackendDispatcherRef APS5_VABI _ZN9Inspector23CanvasBackendDispatcher6createERNS_17BackendDispatcherEPNS_30CanvasBackendDispatcherHandlerE(BackendDispatcher& backendDispatcher, void* agent) {
    return Create<Protocol::Canvas>(backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector23CanvasBackendDispatcherC1ERNS_17BackendDispatcherEPNS_30CanvasBackendDispatcherHandlerE(DomainBackendDispatcher* self, BackendDispatcher& backendDispatcher, void* agent) {
    Construct<Protocol::Canvas>(self, backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector23CanvasBackendDispatcherD0Ev(SupplementalBackendDispatcher* self) {
    DeleteDispatcher(self);
}

void APS5_VABI _ZN9Inspector30CanvasBackendDispatcherHandlerC2ERKS0_(BackendDispatcherHandler* self, const BackendDispatcherHandler&) {
    ConstructHandler<Protocol::Canvas>(self);
}

void APS5_VABI _ZN9Inspector30CanvasBackendDispatcherHandlerC2Ev(BackendDispatcherHandler* self) {
    ConstructHandler<Protocol::Canvas>(self);
}

void APS5_VABI _ZN9Inspector30CanvasBackendDispatcherHandlerD0Ev(BackendDispatcherHandler*) {
    GuestFault_nid_no_patch(__func__);
}

DomainBackendDispatcherRef APS5_VABI _ZN9Inspector24ConsoleBackendDispatcher6createERNS_17BackendDispatcherEPNS_31ConsoleBackendDispatcherHandlerE(BackendDispatcher& backendDispatcher, void* agent) {
    return Create<Protocol::Console>(backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector24ConsoleBackendDispatcherC1ERNS_17BackendDispatcherEPNS_31ConsoleBackendDispatcherHandlerE(DomainBackendDispatcher* self, BackendDispatcher& backendDispatcher, void* agent) {
    Construct<Protocol::Console>(self, backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector24ConsoleBackendDispatcherC2ERNS_17BackendDispatcherEPNS_31ConsoleBackendDispatcherHandlerE(DomainBackendDispatcher* self, BackendDispatcher& backendDispatcher, void* agent) {
    Construct<Protocol::Console>(self, backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector31ConsoleBackendDispatcherHandlerC2ERKS0_(BackendDispatcherHandler* self, const BackendDispatcherHandler&) {
    ConstructHandler<Protocol::Console>(self);
}

void APS5_VABI _ZN9Inspector31ConsoleBackendDispatcherHandlerC2Ev(BackendDispatcherHandler* self) {
    ConstructHandler<Protocol::Console>(self);
}

void APS5_VABI _ZN9Inspector31ConsoleBackendDispatcherHandlerD0Ev(BackendDispatcherHandler*) {
    GuestFault_nid_no_patch(__func__);
}

DomainBackendDispatcherRef APS5_VABI _ZN9Inspector20DOMBackendDispatcher6createERNS_17BackendDispatcherEPNS_27DOMBackendDispatcherHandlerE(BackendDispatcher& backendDispatcher, void* agent) {
    return Create<Protocol::DOM>(backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector20DOMBackendDispatcherC1ERNS_17BackendDispatcherEPNS_27DOMBackendDispatcherHandlerE(DomainBackendDispatcher* self, BackendDispatcher& backendDispatcher, void* agent) {
    Construct<Protocol::DOM>(self, backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector20DOMBackendDispatcherC2ERNS_17BackendDispatcherEPNS_27DOMBackendDispatcherHandlerE(DomainBackendDispatcher* self, BackendDispatcher& backendDispatcher, void* agent) {
    Construct<Protocol::DOM>(self, backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector20DOMBackendDispatcherD0Ev(SupplementalBackendDispatcher* self) {
    DeleteDispatcher(self);
}

void APS5_VABI _ZN9Inspector27DOMBackendDispatcherHandlerC2ERKS0_(BackendDispatcherHandler* self, const BackendDispatcherHandler&) {
    ConstructHandler<Protocol::DOM>(self);
}

void APS5_VABI _ZN9Inspector27DOMBackendDispatcherHandlerC2Ev(BackendDispatcherHandler* self) {
    ConstructHandler<Protocol::DOM>(self);
}

void APS5_VABI _ZN9Inspector27DOMBackendDispatcherHandlerD0Ev(BackendDispatcherHandler*) {
    GuestFault_nid_no_patch(__func__);
}

DomainBackendDispatcherRef APS5_VABI _ZN9Inspector28DOMDebuggerBackendDispatcher6createERNS_17BackendDispatcherEPNS_35DOMDebuggerBackendDispatcherHandlerE(BackendDispatcher& backendDispatcher, void* agent) {
    return Create<Protocol::DOMDebugger>(backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector28DOMDebuggerBackendDispatcherC1ERNS_17BackendDispatcherEPNS_35DOMDebuggerBackendDispatcherHandlerE(DomainBackendDispatcher* self, BackendDispatcher& backendDispatcher, void* agent) {
    Construct<Protocol::DOMDebugger>(self, backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector28DOMDebuggerBackendDispatcherC2ERNS_17BackendDispatcherEPNS_35DOMDebuggerBackendDispatcherHandlerE(DomainBackendDispatcher* self, BackendDispatcher& backendDispatcher, void* agent) {
    Construct<Protocol::DOMDebugger>(self, backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector35DOMDebuggerBackendDispatcherHandlerC2ERKS0_(BackendDispatcherHandler* self, const BackendDispatcherHandler&) {
    ConstructHandler<Protocol::DOMDebugger>(self);
}

void APS5_VABI _ZN9Inspector35DOMDebuggerBackendDispatcherHandlerC2Ev(BackendDispatcherHandler* self) {
    ConstructHandler<Protocol::DOMDebugger>(self);
}

void APS5_VABI _ZN9Inspector35DOMDebuggerBackendDispatcherHandlerD0Ev(BackendDispatcherHandler*) {
    GuestFault_nid_no_patch(__func__);
}

DomainBackendDispatcherRef APS5_VABI _ZN9Inspector27DOMStorageBackendDispatcher6createERNS_17BackendDispatcherEPNS_34DOMStorageBackendDispatcherHandlerE(BackendDispatcher& backendDispatcher, void* agent) {
    return Create<Protocol::DOMStorage>(backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector27DOMStorageBackendDispatcherC1ERNS_17BackendDispatcherEPNS_34DOMStorageBackendDispatcherHandlerE(DomainBackendDispatcher* self, BackendDispatcher& backendDispatcher, void* agent) {
    Construct<Protocol::DOMStorage>(self, backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector27DOMStorageBackendDispatcherC2ERNS_17BackendDispatcherEPNS_34DOMStorageBackendDispatcherHandlerE(DomainBackendDispatcher* self, BackendDispatcher& backendDispatcher, void* agent) {
    Construct<Protocol::DOMStorage>(self, backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector27DOMStorageBackendDispatcherD0Ev(SupplementalBackendDispatcher* self) {
    DeleteDispatcher(self);
}

void APS5_VABI _ZN9Inspector34DOMStorageBackendDispatcherHandlerC2ERKS0_(BackendDispatcherHandler* self, const BackendDispatcherHandler&) {
    ConstructHandler<Protocol::DOMStorage>(self);
}

void APS5_VABI _ZN9Inspector34DOMStorageBackendDispatcherHandlerC2Ev(BackendDispatcherHandler* self) {
    ConstructHandler<Protocol::DOMStorage>(self);
}

void APS5_VABI _ZN9Inspector34DOMStorageBackendDispatcherHandlerD0Ev(BackendDispatcherHandler*) {
    GuestFault_nid_no_patch(__func__);
}

DomainBackendDispatcherRef APS5_VABI _ZN9Inspector25DatabaseBackendDispatcher6createERNS_17BackendDispatcherEPNS_32DatabaseBackendDispatcherHandlerE(BackendDispatcher& backendDispatcher, void* agent) {
    return Create<Protocol::Database>(backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector25DatabaseBackendDispatcherC1ERNS_17BackendDispatcherEPNS_32DatabaseBackendDispatcherHandlerE(DomainBackendDispatcher* self, BackendDispatcher& backendDispatcher, void* agent) {
    Construct<Protocol::Database>(self, backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector25DatabaseBackendDispatcherC2ERNS_17BackendDispatcherEPNS_32DatabaseBackendDispatcherHandlerE(DomainBackendDispatcher* self, BackendDispatcher& backendDispatcher, void* agent) {
    Construct<Protocol::Database>(self, backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector25DatabaseBackendDispatcherD0Ev(SupplementalBackendDispatcher* self) {
    DeleteDispatcher(self);
}

void APS5_VABI _ZN9Inspector32DatabaseBackendDispatcherHandlerC2ERKS0_(BackendDispatcherHandler* self, const BackendDispatcherHandler&) {
    ConstructHandler<Protocol::Database>(self);
}

void APS5_VABI _ZN9Inspector32DatabaseBackendDispatcherHandlerC2Ev(BackendDispatcherHandler* self) {
    ConstructHandler<Protocol::Database>(self);
}

void APS5_VABI _ZN9Inspector32DatabaseBackendDispatcherHandlerD0Ev(BackendDispatcherHandler*) {
    GuestFault_nid_no_patch(__func__);
}

DomainBackendDispatcherRef APS5_VABI _ZN9Inspector25DebuggerBackendDispatcher6createERNS_17BackendDispatcherEPNS_32DebuggerBackendDispatcherHandlerE(BackendDispatcher& backendDispatcher, void* agent) {
    return Create<Protocol::Debugger>(backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector25DebuggerBackendDispatcherC1ERNS_17BackendDispatcherEPNS_32DebuggerBackendDispatcherHandlerE(DomainBackendDispatcher* self, BackendDispatcher& backendDispatcher, void* agent) {
    Construct<Protocol::Debugger>(self, backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector25DebuggerBackendDispatcherC2ERNS_17BackendDispatcherEPNS_32DebuggerBackendDispatcherHandlerE(DomainBackendDispatcher* self, BackendDispatcher& backendDispatcher, void* agent) {
    Construct<Protocol::Debugger>(self, backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector25DebuggerBackendDispatcherD0Ev(SupplementalBackendDispatcher* self) {
    DeleteDispatcher(self);
}

void APS5_VABI _ZN9Inspector32DebuggerBackendDispatcherHandlerC2ERKS0_(BackendDispatcherHandler* self, const BackendDispatcherHandler&) {
    ConstructHandler<Protocol::Debugger>(self);
}

void APS5_VABI _ZN9Inspector32DebuggerBackendDispatcherHandlerC2Ev(BackendDispatcherHandler* self) {
    ConstructHandler<Protocol::Debugger>(self);
}

void APS5_VABI _ZN9Inspector32DebuggerBackendDispatcherHandlerD0Ev(BackendDispatcherHandler*) {
    GuestFault_nid_no_patch(__func__);
}

void APS5_VABI _ZN9Inspector21HeapBackendDispatcherC1ERNS_17BackendDispatcherEPNS_28HeapBackendDispatcherHandlerE(DomainBackendDispatcher* self, BackendDispatcher& backendDispatcher, void* agent) {
    Construct<Protocol::Heap>(self, backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector21HeapBackendDispatcherC2ERNS_17BackendDispatcherEPNS_28HeapBackendDispatcherHandlerE(DomainBackendDispatcher* self, BackendDispatcher& backendDispatcher, void* agent) {
    Construct<Protocol::Heap>(self, backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector28HeapBackendDispatcherHandlerC2ERKS0_(BackendDispatcherHandler* self, const BackendDispatcherHandler&) {
    ConstructHandler<Protocol::Heap>(self);
}

void APS5_VABI _ZN9Inspector28HeapBackendDispatcherHandlerC2Ev(BackendDispatcherHandler* self) {
    ConstructHandler<Protocol::Heap>(self);
}

void APS5_VABI _ZN9Inspector28HeapBackendDispatcherHandlerD0Ev(BackendDispatcherHandler*) {
    GuestFault_nid_no_patch(__func__);
}

DomainBackendDispatcherRef APS5_VABI _ZN9Inspector26InspectorBackendDispatcher6createERNS_17BackendDispatcherEPNS_33InspectorBackendDispatcherHandlerE(BackendDispatcher& backendDispatcher, void* agent) {
    return Create<Protocol::Inspector>(backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector26InspectorBackendDispatcherC1ERNS_17BackendDispatcherEPNS_33InspectorBackendDispatcherHandlerE(DomainBackendDispatcher* self, BackendDispatcher& backendDispatcher, void* agent) {
    Construct<Protocol::Inspector>(self, backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector26InspectorBackendDispatcherC2ERNS_17BackendDispatcherEPNS_33InspectorBackendDispatcherHandlerE(DomainBackendDispatcher* self, BackendDispatcher& backendDispatcher, void* agent) {
    Construct<Protocol::Inspector>(self, backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector26InspectorBackendDispatcherD0Ev(SupplementalBackendDispatcher* self) {
    DeleteDispatcher(self);
}

void APS5_VABI _ZN9Inspector33InspectorBackendDispatcherHandlerC2ERKS0_(BackendDispatcherHandler* self, const BackendDispatcherHandler&) {
    ConstructHandler<Protocol::Inspector>(self);
}

void APS5_VABI _ZN9Inspector33InspectorBackendDispatcherHandlerC2Ev(BackendDispatcherHandler* self) {
    ConstructHandler<Protocol::Inspector>(self);
}

void APS5_VABI _ZN9Inspector33InspectorBackendDispatcherHandlerD0Ev(BackendDispatcherHandler*) {
    GuestFault_nid_no_patch(__func__);
}

DomainBackendDispatcherRef APS5_VABI _ZN9Inspector26LayerTreeBackendDispatcher6createERNS_17BackendDispatcherEPNS_33LayerTreeBackendDispatcherHandlerE(BackendDispatcher& backendDispatcher, void* agent) {
    return Create<Protocol::LayerTree>(backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector26LayerTreeBackendDispatcherC1ERNS_17BackendDispatcherEPNS_33LayerTreeBackendDispatcherHandlerE(DomainBackendDispatcher* self, BackendDispatcher& backendDispatcher, void* agent) {
    Construct<Protocol::LayerTree>(self, backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector26LayerTreeBackendDispatcherC2ERNS_17BackendDispatcherEPNS_33LayerTreeBackendDispatcherHandlerE(DomainBackendDispatcher* self, BackendDispatcher& backendDispatcher, void* agent) {
    Construct<Protocol::LayerTree>(self, backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector26LayerTreeBackendDispatcherD0Ev(SupplementalBackendDispatcher* self) {
    DeleteDispatcher(self);
}

void APS5_VABI _ZN9Inspector33LayerTreeBackendDispatcherHandlerC2ERKS0_(BackendDispatcherHandler* self, const BackendDispatcherHandler&) {
    ConstructHandler<Protocol::LayerTree>(self);
}

void APS5_VABI _ZN9Inspector33LayerTreeBackendDispatcherHandlerC2Ev(BackendDispatcherHandler* self) {
    ConstructHandler<Protocol::LayerTree>(self);
}

void APS5_VABI _ZN9Inspector33LayerTreeBackendDispatcherHandlerD0Ev(BackendDispatcherHandler*) {
    GuestFault_nid_no_patch(__func__);
}

DomainBackendDispatcherRef APS5_VABI _ZN9Inspector24NetworkBackendDispatcher6createERNS_17BackendDispatcherEPNS_31NetworkBackendDispatcherHandlerE(BackendDispatcher& backendDispatcher, void* agent) {
    return Create<Protocol::Network>(backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector24NetworkBackendDispatcherC1ERNS_17BackendDispatcherEPNS_31NetworkBackendDispatcherHandlerE(DomainBackendDispatcher* self, BackendDispatcher& backendDispatcher, void* agent) {
    Construct<Protocol::Network>(self, backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector24NetworkBackendDispatcherC2ERNS_17BackendDispatcherEPNS_31NetworkBackendDispatcherHandlerE(DomainBackendDispatcher* self, BackendDispatcher& backendDispatcher, void* agent) {
    Construct<Protocol::Network>(self, backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector24NetworkBackendDispatcherD0Ev(SupplementalBackendDispatcher* self) {
    DeleteDispatcher(self);
}

void APS5_VABI _ZN9Inspector31NetworkBackendDispatcherHandlerC2ERKS0_(BackendDispatcherHandler* self, const BackendDispatcherHandler&) {
    ConstructHandler<Protocol::Network>(self);
}

void APS5_VABI _ZN9Inspector31NetworkBackendDispatcherHandlerC2Ev(BackendDispatcherHandler* self) {
    ConstructHandler<Protocol::Network>(self);
}

void APS5_VABI _ZN9Inspector31NetworkBackendDispatcherHandlerD0Ev(BackendDispatcherHandler*) {
    GuestFault_nid_no_patch(__func__);
}

DomainBackendDispatcherRef APS5_VABI _ZN9Inspector21PageBackendDispatcher6createERNS_17BackendDispatcherEPNS_28PageBackendDispatcherHandlerE(BackendDispatcher& backendDispatcher, void* agent) {
    return Create<Protocol::Page>(backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector21PageBackendDispatcherC1ERNS_17BackendDispatcherEPNS_28PageBackendDispatcherHandlerE(DomainBackendDispatcher* self, BackendDispatcher& backendDispatcher, void* agent) {
    Construct<Protocol::Page>(self, backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector21PageBackendDispatcherC2ERNS_17BackendDispatcherEPNS_28PageBackendDispatcherHandlerE(DomainBackendDispatcher* self, BackendDispatcher& backendDispatcher, void* agent) {
    Construct<Protocol::Page>(self, backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector28PageBackendDispatcherHandlerC2ERKS0_(BackendDispatcherHandler* self, const BackendDispatcherHandler&) {
    ConstructHandler<Protocol::Page>(self);
}

void APS5_VABI _ZN9Inspector28PageBackendDispatcherHandlerC2Ev(BackendDispatcherHandler* self) {
    ConstructHandler<Protocol::Page>(self);
}

void APS5_VABI _ZN9Inspector28PageBackendDispatcherHandlerD0Ev(BackendDispatcherHandler*) {
    GuestFault_nid_no_patch(__func__);
}

DomainBackendDispatcherRef APS5_VABI _ZN9Inspector24RuntimeBackendDispatcher6createERNS_17BackendDispatcherEPNS_31RuntimeBackendDispatcherHandlerE(BackendDispatcher& backendDispatcher, void* agent) {
    return Create<Protocol::Runtime>(backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector24RuntimeBackendDispatcherC1ERNS_17BackendDispatcherEPNS_31RuntimeBackendDispatcherHandlerE(DomainBackendDispatcher* self, BackendDispatcher& backendDispatcher, void* agent) {
    Construct<Protocol::Runtime>(self, backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector24RuntimeBackendDispatcherC2ERNS_17BackendDispatcherEPNS_31RuntimeBackendDispatcherHandlerE(DomainBackendDispatcher* self, BackendDispatcher& backendDispatcher, void* agent) {
    Construct<Protocol::Runtime>(self, backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector24RuntimeBackendDispatcherD0Ev(SupplementalBackendDispatcher* self) {
    DeleteDispatcher(self);
}

void APS5_VABI _ZN9Inspector31RuntimeBackendDispatcherHandlerC2ERKS0_(BackendDispatcherHandler* self, const BackendDispatcherHandler&) {
    ConstructHandler<Protocol::Runtime>(self);
}

void APS5_VABI _ZN9Inspector31RuntimeBackendDispatcherHandlerC2Ev(BackendDispatcherHandler* self) {
    ConstructHandler<Protocol::Runtime>(self);
}

void APS5_VABI _ZN9Inspector31RuntimeBackendDispatcherHandlerD0Ev(BackendDispatcherHandler*) {
    GuestFault_nid_no_patch(__func__);
}

DomainBackendDispatcherRef APS5_VABI _ZN9Inspector31ScriptProfilerBackendDispatcher6createERNS_17BackendDispatcherEPNS_38ScriptProfilerBackendDispatcherHandlerE(BackendDispatcher& backendDispatcher, void* agent) {
    return Create<Protocol::ScriptProfiler>(backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector31ScriptProfilerBackendDispatcherC1ERNS_17BackendDispatcherEPNS_38ScriptProfilerBackendDispatcherHandlerE(DomainBackendDispatcher* self, BackendDispatcher& backendDispatcher, void* agent) {
    Construct<Protocol::ScriptProfiler>(self, backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector31ScriptProfilerBackendDispatcherC2ERNS_17BackendDispatcherEPNS_38ScriptProfilerBackendDispatcherHandlerE(DomainBackendDispatcher* self, BackendDispatcher& backendDispatcher, void* agent) {
    Construct<Protocol::ScriptProfiler>(self, backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector31ScriptProfilerBackendDispatcherD0Ev(SupplementalBackendDispatcher* self) {
    DeleteDispatcher(self);
}

void APS5_VABI _ZN9Inspector38ScriptProfilerBackendDispatcherHandlerC2ERKS0_(BackendDispatcherHandler* self, const BackendDispatcherHandler&) {
    ConstructHandler<Protocol::ScriptProfiler>(self);
}

void APS5_VABI _ZN9Inspector38ScriptProfilerBackendDispatcherHandlerC2Ev(BackendDispatcherHandler* self) {
    ConstructHandler<Protocol::ScriptProfiler>(self);
}

void APS5_VABI _ZN9Inspector38ScriptProfilerBackendDispatcherHandlerD0Ev(BackendDispatcherHandler*) {
    GuestFault_nid_no_patch(__func__);
}

DomainBackendDispatcherRef APS5_VABI _ZN9Inspector23TargetBackendDispatcher6createERNS_17BackendDispatcherEPNS_30TargetBackendDispatcherHandlerE(BackendDispatcher& backendDispatcher, void* agent) {
    return Create<Protocol::Target>(backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector23TargetBackendDispatcherC1ERNS_17BackendDispatcherEPNS_30TargetBackendDispatcherHandlerE(DomainBackendDispatcher* self, BackendDispatcher& backendDispatcher, void* agent) {
    Construct<Protocol::Target>(self, backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector23TargetBackendDispatcherC2ERNS_17BackendDispatcherEPNS_30TargetBackendDispatcherHandlerE(DomainBackendDispatcher* self, BackendDispatcher& backendDispatcher, void* agent) {
    Construct<Protocol::Target>(self, backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector23TargetBackendDispatcherD0Ev(SupplementalBackendDispatcher* self) {
    DeleteDispatcher(self);
}

void APS5_VABI _ZN9Inspector30TargetBackendDispatcherHandlerC2ERKS0_(BackendDispatcherHandler* self, const BackendDispatcherHandler&) {
    ConstructHandler<Protocol::Target>(self);
}

void APS5_VABI _ZN9Inspector30TargetBackendDispatcherHandlerC2Ev(BackendDispatcherHandler* self) {
    ConstructHandler<Protocol::Target>(self);
}

void APS5_VABI _ZN9Inspector30TargetBackendDispatcherHandlerD0Ev(BackendDispatcherHandler*) {
    GuestFault_nid_no_patch(__func__);
}

DomainBackendDispatcherRef APS5_VABI _ZN9Inspector25TimelineBackendDispatcher6createERNS_17BackendDispatcherEPNS_32TimelineBackendDispatcherHandlerE(BackendDispatcher& backendDispatcher, void* agent) {
    return Create<Protocol::Timeline>(backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector25TimelineBackendDispatcherC1ERNS_17BackendDispatcherEPNS_32TimelineBackendDispatcherHandlerE(DomainBackendDispatcher* self, BackendDispatcher& backendDispatcher, void* agent) {
    Construct<Protocol::Timeline>(self, backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector25TimelineBackendDispatcherC2ERNS_17BackendDispatcherEPNS_32TimelineBackendDispatcherHandlerE(DomainBackendDispatcher* self, BackendDispatcher& backendDispatcher, void* agent) {
    Construct<Protocol::Timeline>(self, backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector25TimelineBackendDispatcherD0Ev(SupplementalBackendDispatcher* self) {
    DeleteDispatcher(self);
}

void APS5_VABI _ZN9Inspector32TimelineBackendDispatcherHandlerC2ERKS0_(BackendDispatcherHandler* self, const BackendDispatcherHandler&) {
    ConstructHandler<Protocol::Timeline>(self);
}

DomainBackendDispatcherRef APS5_VABI _ZN9Inspector23WorkerBackendDispatcher6createERNS_17BackendDispatcherEPNS_30WorkerBackendDispatcherHandlerE(BackendDispatcher& backendDispatcher, void* agent) {
    return Create<Protocol::Worker>(backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector23WorkerBackendDispatcherC1ERNS_17BackendDispatcherEPNS_30WorkerBackendDispatcherHandlerE(DomainBackendDispatcher* self, BackendDispatcher& backendDispatcher, void* agent) {
    Construct<Protocol::Worker>(self, backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector23WorkerBackendDispatcherC2ERNS_17BackendDispatcherEPNS_30WorkerBackendDispatcherHandlerE(DomainBackendDispatcher* self, BackendDispatcher& backendDispatcher, void* agent) {
    Construct<Protocol::Worker>(self, backendDispatcher, agent);
}

void APS5_VABI _ZN9Inspector23WorkerBackendDispatcherD0Ev(SupplementalBackendDispatcher* self) {
    DeleteDispatcher(self);
}

void APS5_VABI _ZN9Inspector30WorkerBackendDispatcherHandlerC2ERKS0_(BackendDispatcherHandler* self, const BackendDispatcherHandler&) {
    ConstructHandler<Protocol::Worker>(self);
}

void APS5_VABI _ZN9Inspector30WorkerBackendDispatcherHandlerC2Ev(BackendDispatcherHandler* self) {
    ConstructHandler<Protocol::Worker>(self);
}

void APS5_VABI _ZN9Inspector30WorkerBackendDispatcherHandlerD0Ev(BackendDispatcherHandler*) {
    GuestFault_nid_no_patch(__func__);
}

void APS5_VABI _ZN9Inspector31NetworkBackendDispatcherHandler20LoadResourceCallback11sendSuccessERKN3WTF6StringES5_i(CallbackBase* self, const String& content, const String& mimeType, int status) {
    Ref<Object> response = _ZN3WTF8JSONImpl6Object6createEv();
    SetValue(*response, MakeString({"content"}), _ZN3WTF8JSONImpl5Value6createERKNS_6StringE(content));
    SetValue(*response, MakeString({"mimeType"}), _ZN3WTF8JSONImpl5Value6createERKNS_6StringE(mimeType));
    SetValue(*response, MakeString({"status"}), _ZN3WTF8JSONImpl5Value6createEi(status));
    SendSuccess(Checked(self), std::move(response));
}

void APS5_VABI _ZN9Inspector31NetworkBackendDispatcherHandler20LoadResourceCallbackD1Ev(CallbackBase* self) {
    _ZN9Inspector17BackendDispatcher12CallbackBaseD2Ev(self);
}

void APS5_VABI _ZN9Inspector32DatabaseBackendDispatcherHandler18ExecuteSQLCallbackD1Ev(CallbackBase* self) {
    _ZN9Inspector17BackendDispatcher12CallbackBaseD2Ev(self);
}

void APS5_VABI _ZN9Inspector32DatabaseBackendDispatcherHandler18ExecuteSQLCallbackD2Ev(CallbackBase* self) {
    _ZN9Inspector17BackendDispatcher12CallbackBaseD2Ev(self);
}

}
