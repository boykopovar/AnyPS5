// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/JavaScriptCore/inspector/InspectorBackendDispatcher.cpp
/*
 * Copyright (C) 2013-2017 Apple Inc. All Rights Reserved.
 * Copyright (C) 2011 The Chromium Authors. All rights reserved.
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

#include "prx/libSceNKWebKit/include/InspectorBackendDispatcherExports.hpp"

#include "prx/libSceNKWebKit/include/InspectorFrontendRouterExports.hpp"
#include "prx/libSceNKWebKit/include/JsonExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/WtfHashTable.hpp"
#include "prx/libSceNKWebKit/src/WtfJsonAccess.hpp"
#include "prx/libSceNKWebKit/src/WtfStringKey.hpp"
#include "prx/libSceNKWebKit/src/WtfVectorGrowth.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"

#include <array>
#include <optional>
#include <stdexcept>
#include <string_view>

namespace NKWebKit::InspectorAbi {

struct DomainEntry {
    WtfAbi::String domain;
    SupplementalBackendDispatcher* dispatcher;
};

static_assert(sizeof(DomainEntry) == 16);
static_assert(offsetof(DomainEntry, domain) == 0);
static_assert(offsetof(DomainEntry, dispatcher) == 8);

}  // namespace NKWebKit::InspectorAbi

namespace {

using NKWebKit::InspectorAbi::BackendDispatcher;
using NKWebKit::InspectorAbi::BackendDispatcherRef;
using NKWebKit::InspectorAbi::CallbackBase;
using NKWebKit::InspectorAbi::DomainEntry;
using NKWebKit::InspectorAbi::FrontendRouterRef;
using NKWebKit::InspectorAbi::OptionalRequestId;
using NKWebKit::InspectorAbi::ProtocolError;
using NKWebKit::InspectorAbi::ProtocolErrorCode;
using NKWebKit::InspectorAbi::SupplementalBackendDispatcher;
using NKWebKit::InspectorAbi::SupplementalBackendDispatcherVtable;
using NKWebKit::JsonAbi::Array;
using NKWebKit::JsonAbi::MakeString;
using NKWebKit::JsonAbi::Object;
using NKWebKit::JsonAbi::Ref;
using NKWebKit::JsonAbi::RefPtr;
using NKWebKit::JsonAbi::Value;
using NKWebKit::JsonAbi::ValueType;
using NKWebKit::WtfAbi::String;

constexpr std::array<int, 6> ErrorCodes = {-32700, -32600, -32601, -32602, -32603, -32000};

using DomainTable = NKWebKit::WtfAbi::HashTable<NKWebKit::WtfAbi::StringKeyTraits<DomainEntry, &DomainEntry::domain>>;

template<typename T>
T& Checked(T* self) {
    if (!self) throw std::invalid_argument("null Inspector::BackendDispatcher object");
    return *self;
}

class ScopedRequestId {
public:
    ScopedRequestId(OptionalRequestId& target, OptionalRequestId value) : scoped(target), previous(target) { target = value; }
    ScopedRequestId(const ScopedRequestId&) = delete;
    ScopedRequestId& operator=(const ScopedRequestId&) = delete;
    ~ScopedRequestId() { scoped = previous; }

private:
    OptionalRequestId& scoped;
    OptionalRequestId previous;
};

void ClearErrors(BackendDispatcher& dispatcher) {
    ProtocolError* errors = std::exchange(dispatcher.errors, nullptr);
    const unsigned count = std::exchange(dispatcher.errorCount, 0);
    dispatcher.errorCapacity = 0;
    for (unsigned i = 0; i < count; ++i) errors[i].~ProtocolError();
    if (errors) _ZN3WTF8fastFreeEPv(errors);
}

int ErrorNumber(ProtocolErrorCode code) {
    const auto index = static_cast<std::size_t>(code);
    if (index >= ErrorCodes.size()) throw std::invalid_argument("Inspector::BackendDispatcher::CommonErrorCode");
    return ErrorCodes[index];
}

void SetMember(Object& object, std::string_view name, Ref<Value>&& value) {
    NKWebKit::JsonAbi::SetValue(object, MakeString({name}), std::move(value));
}

Ref<Object> ErrorObject(int code, const String& message) {
    Ref<Object> error = _ZN3WTF8JSONImpl6Object6createEv();
    SetMember(*error, "code", _ZN3WTF8JSONImpl5Value6createEi(code));
    SetMember(*error, "message", _ZN3WTF8JSONImpl5Value6createERKNS_6StringE(message));
    return error;
}

void SendToFrontends(const BackendDispatcher& dispatcher, const Value& message) {
    const String text = NKWebKit::JsonAbi::ToJSONString(message);
    _ZNK9Inspector14FrontendRouter12sendResponseERKN3WTF6StringE(dispatcher.frontendRouter, &text);
}

void SendPendingErrors(BackendDispatcher& dispatcher) {
    int code = ErrorNumber(ProtocolErrorCode::InternalError);
    String message;
    Ref<Array> payload = _ZN3WTF8JSONImpl5Array6createEv();
    for (unsigned i = 0; i < dispatcher.errorCount; ++i) {
        code = ErrorNumber(dispatcher.errors[i].code);
        message = dispatcher.errors[i].message;
        NKWebKit::JsonAbi::PushValue(*payload, ErrorObject(code, message));
    }
    Ref<Object> topLevelError = ErrorObject(code, message);
    SetMember(*topLevelError, "data", std::move(payload));
    Ref<Object> response = _ZN3WTF8JSONImpl6Object6createEv();
    SetMember(*response, "error", std::move(topLevelError));
    SetMember(*response, "id", dispatcher.currentRequestId.hasValue ? _ZN3WTF8JSONImpl5Value6createEi(static_cast<int>(dispatcher.currentRequestId.value)) : _ZN3WTF8JSONImpl5Value4nullEv());
    SendToFrontends(dispatcher, *response);
    ClearErrors(dispatcher);
    dispatcher.currentRequestId.hasValue = false;
}

void ReportProtocolError(BackendDispatcher& dispatcher, OptionalRequestId relatedRequestId, ProtocolErrorCode code, const String& message) {
    if (!dispatcher.currentRequestId.hasValue) dispatcher.currentRequestId = relatedRequestId;
    new (NKWebKit::WtfAbi::AppendSlot(dispatcher.errors, dispatcher.errorCapacity, dispatcher.errorCount)) ProtocolError{code, message};
}

void Reject(BackendDispatcher& dispatcher, ProtocolErrorCode code, const String& message) {
    ReportProtocolError(dispatcher, dispatcher.currentRequestId, code, message);
    SendPendingErrors(dispatcher);
}

struct DomainAndMethod {
    String domain;
    String method;
};

std::optional<DomainAndMethod> SplitMethod(const String& text) {
    const auto view = NKWebKit::WtfAbi::ViewOf(text.impl);
    unsigned separator = view.length;
    for (unsigned i = 0; i < view.length; ++i) {
        if (NKWebKit::WtfAbi::CodeUnitAt(view, i) != u'.') continue;
        if (separator != view.length) return std::nullopt;
        separator = i;
    }
    if (!separator || separator == view.length || separator + 1 == view.length) return std::nullopt;
    return DomainAndMethod{NKWebKit::WtfAbi::SubstringSharingImpl(text, 0, separator), NKWebKit::WtfAbi::SubstringSharingImpl(text, separator + 1, view.length - separator - 1)};
}

void DispatchToDomain(BackendDispatcher& dispatcher, std::int64_t requestId, Ref<Object>&& message) {
    const ScopedRequestId scope(dispatcher.currentRequestId, {requestId, true});
    const RefPtr<Value> method = NKWebKit::JsonAbi::GetValue(*message, MakeString({"method"}));
    if (!method) return Reject(dispatcher, ProtocolErrorCode::InvalidRequest, MakeString({"'method' property wasn't found"}));
    if (method->valueType != ValueType::String || !method->data.string)
        return Reject(dispatcher, ProtocolErrorCode::InvalidRequest, MakeString({"The type of 'method' property must be string"}));
    method->data.string->refCount += 2;
    const std::optional<DomainAndMethod> target = SplitMethod(String(method->data.string));
    if (!target)
        return Reject(dispatcher, ProtocolErrorCode::InvalidRequest, MakeString({"The 'method' property was formatted incorrectly. It should be 'Domain.method'"}));
    const DomainEntry* entry = DomainTable{dispatcher.dispatchers}.Find(target->domain);
    if (!entry || !entry->dispatcher)
        return Reject(dispatcher, ProtocolErrorCode::MethodNotFound, MakeString({"'", target->domain, "' domain was not found"}));
    entry->dispatcher->vtable->dispatch(entry->dispatcher, requestId, target->method, std::move(message));
    if (dispatcher.errorCount) SendPendingErrors(dispatcher);
}

std::optional<std::int64_t> RequestId(const Value& id) {
    double number;
    if (!_ZNK3WTF8JSONImpl5Value8asDoubleERd(&id, number)) return std::nullopt;
    if (NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V610) return static_cast<std::int64_t>(number);
    return static_cast<int>(number);
}

void Dispatch(BackendDispatcher& dispatcher, const String& text) {
    const BackendDispatcherRef protect(dispatcher);
    std::optional<std::int64_t> requestId;
    RefPtr<Object> message;
    {
        const ScopedRequestId scope(dispatcher.currentRequestId, {0, false});
        const RefPtr<Value> parsed = NKWebKit::JsonAbi::ParseJSON(NKWebKit::WtfAbi::ViewOf(text.impl));
        if (!parsed) return Reject(dispatcher, ProtocolErrorCode::ParseError, MakeString({"Message must be in JSON format"}));
        message = parsed->vptr->asObject(parsed.Get());
        if (!message) return Reject(dispatcher, ProtocolErrorCode::InvalidRequest, MakeString({"Message must be a JSONified object"}));
        const RefPtr<Value> id = NKWebKit::JsonAbi::GetValue(*message, MakeString({"id"}));
        if (!id) return Reject(dispatcher, ProtocolErrorCode::InvalidRequest, MakeString({"'id' property was not found"}));
        requestId = RequestId(*id);
        if (!requestId) return Reject(dispatcher, ProtocolErrorCode::InvalidRequest, MakeString({"The type of 'id' property must be integer"}));
    }
    DispatchToDomain(dispatcher, *requestId, Ref<Object>::Adopt(message.Leak()));
}

void Destroy(BackendDispatcher& dispatcher) {
    ClearErrors(dispatcher);
    DomainTable{std::exchange(dispatcher.dispatchers, nullptr)}.Destroy();
    const FrontendRouterRef router(std::exchange(dispatcher.frontendRouter, nullptr));
}

const struct {
    std::ptrdiff_t offsetToTop;
    const void* typeInfo;
    SupplementalBackendDispatcherVtable dispatch;
} SupplementalBackendDispatcherTable = {
    0,
    nullptr,
    {
        &_ZN9Inspector29SupplementalBackendDispatcherD1Ev,
        &_ZN9Inspector29SupplementalBackendDispatcherD0Ev,
        reinterpret_cast<decltype(SupplementalBackendDispatcherVtable::dispatch)>(&__cxa_pure_virtual_nid_postfix),
    },
};

}  // namespace

namespace NKWebKit::InspectorAbi {

BackendDispatcher* Retain(BackendDispatcher* dispatcher) {
    if (dispatcher) ++dispatcher->refCount;
    return dispatcher;
}

void Release(BackendDispatcher* dispatcher) {
    if (!dispatcher || --dispatcher->refCount) return;
    _ZN9Inspector17BackendDispatcherD1Ev(dispatcher);
    _ZN3WTF8fastFreeEPv(dispatcher);
}

void SendResponse(BackendDispatcher& dispatcher, std::int64_t requestId, Ref<Object>&& result) {
    Ref<Object> response = _ZN3WTF8JSONImpl6Object6createEv();
    SetMember(*response, "result", std::move(result));
    SetMember(*response, "id", _ZN3WTF8JSONImpl5Value6createEi(static_cast<int>(requestId)));
    SendToFrontends(dispatcher, *response);
}

void SendSuccess(CallbackBase& callback, Ref<Object>&& result) {
    if (callback.alreadySent) return;
    callback.alreadySent = true;
    SendResponse(Checked(callback.backendDispatcher), callback.requestId, std::move(result));
}

}  // namespace NKWebKit::InspectorAbi

extern "C" {

bool APS5_VABI _ZNK9Inspector17BackendDispatcher12CallbackBase8isActiveEv(const CallbackBase* self) {
    const CallbackBase& callback = Checked(self);
    return !callback.alreadySent && _ZNK9Inspector17BackendDispatcher8isActiveEv(callback.backendDispatcher);
}

void APS5_VABI _ZN9Inspector17BackendDispatcher12CallbackBase7disableEv(CallbackBase* self) {
    Checked(self).alreadySent = true;
}

void APS5_VABI _ZN9Inspector17BackendDispatcher12CallbackBase11sendFailureERKN3WTF6StringE(CallbackBase* self, const String& error) {
    CallbackBase& callback = Checked(self);
    if (callback.alreadySent) return;
    callback.alreadySent = true;
    BackendDispatcher& dispatcher = Checked(callback.backendDispatcher);
    ReportProtocolError(dispatcher, {callback.requestId, true}, ProtocolErrorCode::ServerError, error);
    SendPendingErrors(dispatcher);
}

void APS5_VABI _ZN9Inspector17BackendDispatcher12CallbackBaseD2Ev(CallbackBase* self) {
    NKWebKit::InspectorAbi::Release(std::exchange(Checked(self).backendDispatcher, nullptr));
}

void APS5_VABI _ZN9Inspector17BackendDispatcher12CallbackBaseD1Ev(CallbackBase* self) {
    _ZN9Inspector17BackendDispatcher12CallbackBaseD2Ev(self);
}

bool APS5_VABI _ZNK9Inspector17BackendDispatcher8isActiveEv(const BackendDispatcher* self) {
    return _ZNK9Inspector14FrontendRouter12hasFrontendsEv(Checked(self).frontendRouter);
}

bool APS5_VABI _ZNK9Inspector17BackendDispatcher17hasProtocolErrorsEv(const BackendDispatcher* self) {
    return Checked(self).errorCount != 0;
}

void APS5_VABI _ZN9Inspector17BackendDispatcher27registerDispatcherForDomainERKN3WTF6StringEPNS_29SupplementalBackendDispatcherE(BackendDispatcher* self, const String& domain, SupplementalBackendDispatcher* dispatcher) {
    BackendDispatcher& backendDispatcher = Checked(self);
    DomainTable table{backendDispatcher.dispatchers};
    table.Add(domain).entry->dispatcher = dispatcher;
    backendDispatcher.dispatchers = table.table;
}

void APS5_VABI _ZN9Inspector17BackendDispatcher19reportProtocolErrorENS0_15CommonErrorCodeERKN3WTF6StringE(BackendDispatcher* self, ProtocolErrorCode errorCode, const String& errorMessage) {
    BackendDispatcher& dispatcher = Checked(self);
    ReportProtocolError(dispatcher, dispatcher.currentRequestId, errorCode, errorMessage);
}

void APS5_VABI _ZN9Inspector17BackendDispatcher17sendPendingErrorsEv(BackendDispatcher* self) {
    SendPendingErrors(Checked(self));
}

void APS5_VABI _ZN9Inspector17BackendDispatcher8dispatchERKN3WTF6StringE(BackendDispatcher* self, const String& message) {
    Dispatch(Checked(self), message);
}

void APS5_VABI _ZN9Inspector17BackendDispatcherD2Ev(BackendDispatcher* self) {
    Destroy(Checked(self));
}

void APS5_VABI _ZN9Inspector29SupplementalBackendDispatcherC2ERNS_17BackendDispatcherE(SupplementalBackendDispatcher* self, BackendDispatcher& backendDispatcher) {
    SupplementalBackendDispatcher& dispatcher = Checked(self);
    dispatcher.vtable = &SupplementalBackendDispatcherTable.dispatch;
    dispatcher.refCount = 1;
    dispatcher.backendDispatcher = NKWebKit::InspectorAbi::Retain(&backendDispatcher);
}

void APS5_VABI _ZN9Inspector29SupplementalBackendDispatcherD2Ev(SupplementalBackendDispatcher* self) {
    SupplementalBackendDispatcher& dispatcher = Checked(self);
    dispatcher.vtable = &SupplementalBackendDispatcherTable.dispatch;
    NKWebKit::InspectorAbi::Release(std::exchange(dispatcher.backendDispatcher, nullptr));
}

void APS5_VABI _ZN9Inspector29SupplementalBackendDispatcherD1Ev(SupplementalBackendDispatcher* self) {
    _ZN9Inspector29SupplementalBackendDispatcherD2Ev(self);
}

void APS5_VABI _ZN9Inspector29SupplementalBackendDispatcherD0Ev(SupplementalBackendDispatcher*) {
    GuestFault_nid_no_patch(__func__);
}

}
