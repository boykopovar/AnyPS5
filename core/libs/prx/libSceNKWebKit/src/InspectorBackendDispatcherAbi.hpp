// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/JavaScriptCore/inspector/InspectorBackendDispatcher.h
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

#pragma once

#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/src/InspectorFrontendRouterAbi.hpp"
#include "prx/libSceNKWebKit/src/WtfJsonTypes.hpp"

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace NKWebKit::InspectorAbi {

enum class ProtocolErrorCode : unsigned {
    ParseError,
    InvalidRequest,
    MethodNotFound,
    InvalidParams,
    InternalError,
    ServerError
};

struct ProtocolError {
    ProtocolErrorCode code;
    WtfAbi::String message;
};

struct OptionalRequestId {
    std::int64_t value;
    bool hasValue;
};

struct DomainEntry;
struct SupplementalBackendDispatcher;

struct BackendDispatcher {
    unsigned refCount;
    FrontendRouter* frontendRouter;
    DomainEntry* dispatchers;
    ProtocolError* errors;
    unsigned errorCapacity;
    unsigned errorCount;
    OptionalRequestId currentRequestId;
};

struct SupplementalBackendDispatcherVtable {
    void (APS5_VABI *completeDestructor)(SupplementalBackendDispatcher*);
    void (APS5_VABI *deletingDestructor)(SupplementalBackendDispatcher*);
    void (APS5_VABI *dispatch)(SupplementalBackendDispatcher*, std::int64_t requestId, const WtfAbi::String& method, JsonAbi::Ref<JsonAbi::Object>&& message);
};

struct SupplementalBackendDispatcher {
    const SupplementalBackendDispatcherVtable* vtable;
    unsigned refCount;
    BackendDispatcher* backendDispatcher;
};

struct CallbackBase {
    unsigned refCount;
    BackendDispatcher* backendDispatcher;
    std::int64_t requestId;
    bool alreadySent;
};

BackendDispatcher* Retain(BackendDispatcher* dispatcher);
void Release(BackendDispatcher* dispatcher);
void SendResponse(BackendDispatcher& dispatcher, std::int64_t requestId, JsonAbi::Ref<JsonAbi::Object>&& result);
void SendSuccess(CallbackBase& callback, JsonAbi::Ref<JsonAbi::Object>&& result);

struct BackendDispatcherRef {
    BackendDispatcher* ptr;
    explicit BackendDispatcherRef(BackendDispatcher& dispatcher) : ptr(Retain(&dispatcher)) {}
    BackendDispatcherRef(const BackendDispatcherRef&) = delete;
    BackendDispatcherRef& operator=(const BackendDispatcherRef&) = delete;
    ~BackendDispatcherRef() { Release(ptr); }
};

static_assert(sizeof(ProtocolErrorCode) == 4);
static_assert(sizeof(ProtocolError) == 16);
static_assert(offsetof(ProtocolError, code) == 0);
static_assert(offsetof(ProtocolError, message) == 8);
static_assert(sizeof(OptionalRequestId) == 16);
static_assert(offsetof(OptionalRequestId, value) == 0);
static_assert(offsetof(OptionalRequestId, hasValue) == 8);
static_assert(sizeof(BackendDispatcher) == 56);
static_assert(offsetof(BackendDispatcher, refCount) == 0);
static_assert(offsetof(BackendDispatcher, frontendRouter) == 8);
static_assert(offsetof(BackendDispatcher, dispatchers) == 16);
static_assert(offsetof(BackendDispatcher, errors) == 24);
static_assert(offsetof(BackendDispatcher, errorCapacity) == 32);
static_assert(offsetof(BackendDispatcher, errorCount) == 36);
static_assert(offsetof(BackendDispatcher, currentRequestId) == 40);
static_assert(sizeof(SupplementalBackendDispatcherVtable) == 24);
static_assert(sizeof(SupplementalBackendDispatcher) == 24);
static_assert(offsetof(SupplementalBackendDispatcher, vtable) == 0);
static_assert(offsetof(SupplementalBackendDispatcher, refCount) == 8);
static_assert(offsetof(SupplementalBackendDispatcher, backendDispatcher) == 16);
static_assert(sizeof(CallbackBase) == 32);
static_assert(offsetof(CallbackBase, refCount) == 0);
static_assert(offsetof(CallbackBase, backendDispatcher) == 8);
static_assert(offsetof(CallbackBase, requestId) == 16);
static_assert(offsetof(CallbackBase, alreadySent) == 24);

}  // namespace NKWebKit::InspectorAbi
