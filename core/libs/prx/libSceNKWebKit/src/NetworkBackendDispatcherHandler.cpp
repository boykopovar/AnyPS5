/*
 * Derived from Source/JavaScriptCore/inspector/InspectorBackendDispatcher.h,
 * Source/JavaScriptCore/inspector/InspectorBackendDispatcher.cpp,
 * Source/JavaScriptCore/inspector/protocol/Network.json, and
 * Source/JavaScriptCore/inspector/scripts/codegen/cpp_generator_templates.py
 * at github.com/neonmodder123/PS5-WebKit-11.x commit 80f77e94c63ee7202eec3d4b5b1a021dd89011ba.
 */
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

#include "prx/libc/include/Api.hpp"
#include "prx/libSceNKWebKit/include/InspectorFrontendRouterExports.hpp"
#include "prx/libSceNKWebKit/include/NetworkBackendDispatcherHandlerExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/WtfTextAbi.hpp"

#include <atomic>
#include <cinttypes>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <stdexcept>
#include <utility>

namespace {

using NKWebKit::InspectorAbi::FrontendRouter;
using NKWebKit::WtfAbi::AppendCharacter;
using NKWebKit::WtfAbi::AppendCString;
using NKWebKit::WtfAbi::Clear;
using NKWebKit::WtfAbi::Release;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringBuilder;
using NKWebKit::WtfAbi::StringImpl;
using NKWebKit::WtfAbi::ToString;

struct HandlerBase {
    const void* const* vptr;
};

template<std::size_t SlotCount>
struct Vtable {
    std::ptrdiff_t offsetToTop;
    const void* typeInfo;
    const void* slots[SlotCount];
};

struct DispatcherEntry {
    String key;
    void* value;
};

struct DispatcherMap {
    DispatcherEntry* table;
};

struct ProtocolError {
    int code;
    String message;
};

struct ProtocolErrorVector {
    ProtocolError* buffer;
    unsigned capacity;
    unsigned size;
};

struct OptionalLong {
    std::int64_t value;
    bool hasValue;
};

struct BackendDispatcher {
    unsigned refCount;
    FrontendRouter* frontendRouter;
    DispatcherMap dispatchers;
    ProtocolErrorVector protocolErrors;
    OptionalLong currentRequestId;
};

struct LoadResourceCallback {
    unsigned refCount;
    BackendDispatcher* backendDispatcher;
    std::int64_t requestId;
    bool alreadySent;
};

static_assert(sizeof(HandlerBase) == 8);
static_assert(offsetof(HandlerBase, vptr) == 0);
static_assert(sizeof(DispatcherEntry) == 16);
static_assert(offsetof(DispatcherEntry, key) == 0);
static_assert(offsetof(DispatcherEntry, value) == 8);
static_assert(sizeof(DispatcherMap) == 8);
static_assert(sizeof(ProtocolError) == 16);
static_assert(offsetof(ProtocolError, code) == 0);
static_assert(offsetof(ProtocolError, message) == 8);
static_assert(sizeof(ProtocolErrorVector) == 16);
static_assert(offsetof(ProtocolErrorVector, buffer) == 0);
static_assert(offsetof(ProtocolErrorVector, capacity) == 8);
static_assert(offsetof(ProtocolErrorVector, size) == 12);
static_assert(sizeof(OptionalLong) == 16);
static_assert(offsetof(OptionalLong, value) == 0);
static_assert(offsetof(OptionalLong, hasValue) == 8);
static_assert(sizeof(BackendDispatcher) == 56);
static_assert(offsetof(BackendDispatcher, refCount) == 0);
static_assert(offsetof(BackendDispatcher, frontendRouter) == 8);
static_assert(offsetof(BackendDispatcher, dispatchers) == 16);
static_assert(offsetof(BackendDispatcher, protocolErrors) == 24);
static_assert(offsetof(BackendDispatcher, currentRequestId) == 40);
static_assert(sizeof(LoadResourceCallback) == 32);
static_assert(offsetof(LoadResourceCallback, refCount) == 0);
static_assert(offsetof(LoadResourceCallback, backendDispatcher) == 8);
static_assert(offsetof(LoadResourceCallback, requestId) == 16);
static_assert(offsetof(LoadResourceCallback, alreadySent) == 24);

constexpr std::size_t HashTableMetadataSize = 4 * sizeof(unsigned);
constexpr int HashTableSizeOffset = -1;
constexpr unsigned MaxHashTableSize = 1U << 24;

template<typename T>
T& Checked(T* ptr, const char* message) {
    if (!ptr) throw std::invalid_argument(message);
    return *ptr;
}

template<typename Function>
const void* Slot(Function function) {
    return reinterpret_cast<const void*>(function);
}

void APS5_VABI EmptyDestructor(HandlerBase* self) {
    Checked(self, "null Inspector::NetworkBackendDispatcherHandler");
}

void APS5_VABI GlobalDeletingDestructor(HandlerBase* self) {
    EmptyDestructor(self);
    _ZdlPv_nid_postfix(self);
}

const void* PureVirtual() {
    return Slot(&__cxa_pure_virtual_nid_postfix);
}

const Vtable<18> NetworkBackendDispatcherHandlerVtable = {
    0,
    nullptr,
    {
        PureVirtual(),
        PureVirtual(),
        PureVirtual(),
        PureVirtual(),
        PureVirtual(),
        PureVirtual(),
        PureVirtual(),
        PureVirtual(),
        PureVirtual(),
        PureVirtual(),
        PureVirtual(),
        PureVirtual(),
        PureVirtual(),
        PureVirtual(),
        PureVirtual(),
        PureVirtual(),
        Slot(&EmptyDestructor),
        Slot(&GlobalDeletingDestructor),
    },
};

static_assert(sizeof(NetworkBackendDispatcherHandlerVtable) == 160);
static_assert(offsetof(Vtable<18>, slots) == 16);

StringImpl* DeletedKey() {
    return reinterpret_cast<StringImpl*>(~std::uintptr_t(0));
}

void DestroyProtocolErrors(ProtocolErrorVector& errors) {
    if (errors.buffer) {
        if (errors.size > errors.capacity) throw std::length_error("Inspector::BackendDispatcher protocol error vector size exceeds capacity");
        for (unsigned i = 0; i < errors.size; ++i) {
            Release(std::exchange(errors.buffer[i].message.impl, nullptr));
        }
        _ZN3WTF8fastFreeEPv(errors.buffer);
        errors.buffer = nullptr;
    }
    errors.capacity = 0;
    errors.size = 0;
}

void DestroyDispatchers(DispatcherMap& map) {
    DispatcherEntry* table = map.table;
    if (!table) return;
    const auto* metadata = reinterpret_cast<const unsigned*>(table);
    const unsigned tableSize = metadata[HashTableSizeOffset];
    if (tableSize > MaxHashTableSize) throw std::length_error("Inspector::BackendDispatcher dispatcher table size exceeds limit");
    for (unsigned i = 0; i < tableSize; ++i) {
        StringImpl* key = table[i].key.impl;
        if (!key || key == DeletedKey()) continue;
        table[i].key.impl = nullptr;
        Release(key);
    }
    _ZN3WTF8fastFreeEPv(reinterpret_cast<unsigned char*>(table) - HashTableMetadataSize);
    map.table = nullptr;
}

void ReleaseFrontendRouter(FrontendRouter* router) {
    if (!router) return;
    std::atomic_ref<unsigned> refCount(router->refCount);
    if (refCount.fetch_sub(1, std::memory_order_acq_rel) != 1) return;
    _ZN9Inspector14FrontendRouterD1Ev(router);
    _ZN3WTF8fastFreeEPv(router);
}

void DerefBackendDispatcher(BackendDispatcher* dispatcher) {
    if (!dispatcher) return;
    if (--dispatcher->refCount != 0) return;
    DestroyProtocolErrors(dispatcher->protocolErrors);
    DestroyDispatchers(dispatcher->dispatchers);
    ReleaseFrontendRouter(std::exchange(dispatcher->frontendRouter, nullptr));
    _ZN3WTF8fastFreeEPv(dispatcher);
}

struct ScopedStringBuilder {
    StringBuilder value{};
    ScopedStringBuilder() {
        value.shouldCrashOnOverflow = true;
        value.is8Bit = true;
    }
    ScopedStringBuilder(const ScopedStringBuilder&) = delete;
    ScopedStringBuilder& operator=(const ScopedStringBuilder&) = delete;
    ~ScopedStringBuilder() {
        Clear(value);
    }
};

void AppendInt(StringBuilder& builder, int value) {
    char buffer[32];
    const int written = std::snprintf(buffer, sizeof(buffer), "%d", value);
    if (written < 0 || static_cast<std::size_t>(written) >= sizeof(buffer)) throw std::runtime_error("failed to format JSON integer");
    AppendCString(builder, buffer);
}

void AppendInt64(StringBuilder& builder, std::int64_t value) {
    char buffer[32];
    const int written = std::snprintf(buffer, sizeof(buffer), "%" PRId64, value);
    if (written < 0 || static_cast<std::size_t>(written) >= sizeof(buffer)) throw std::runtime_error("failed to format JSON request id");
    AppendCString(builder, buffer);
}

}  // namespace

extern "C" {

void APS5_VABI _ZN9Inspector31NetworkBackendDispatcherHandler20LoadResourceCallback11sendSuccessERKN3WTF6StringES5_i(void* self, const String* content, const String* mimeType, int status) {
    auto& callback = Checked(static_cast<LoadResourceCallback*>(self), "null Inspector::NetworkBackendDispatcherHandler::LoadResourceCallback");
    const auto& contentString = Checked(content, "null content string");
    const auto& mimeTypeString = Checked(mimeType, "null mimeType string");
    if (callback.alreadySent) return;
    auto& dispatcher = Checked(callback.backendDispatcher, "null Inspector::BackendDispatcher");
    if (dispatcher.protocolErrors.size != 0) throw std::logic_error("Inspector::BackendDispatcher has pending protocol errors");
    FrontendRouter& router = Checked(dispatcher.frontendRouter, "null Inspector::FrontendRouter");
    callback.alreadySent = true;
    ScopedStringBuilder builder;
    AppendCString(builder.value, "{\"result\":{\"content\":");
    _ZN3WTF13StringBuilder22appendQuotedJSONStringERKNS_6StringE(&builder.value, contentString);
    AppendCString(builder.value, ",\"mimeType\":");
    _ZN3WTF13StringBuilder22appendQuotedJSONStringERKNS_6StringE(&builder.value, mimeTypeString);
    AppendCString(builder.value, ",\"status\":");
    AppendInt(builder.value, status);
    AppendCString(builder.value, "},\"id\":");
    AppendInt64(builder.value, callback.requestId);
    AppendCharacter(builder.value, '}');
    String response = ToString(builder.value);
    _ZNK9Inspector14FrontendRouter12sendResponseERKN3WTF6StringE(&router, &response);
}

void APS5_VABI _ZN9Inspector31NetworkBackendDispatcherHandler20LoadResourceCallbackD1Ev(void* self) {
    auto& callback = Checked(static_cast<LoadResourceCallback*>(self), "null Inspector::NetworkBackendDispatcherHandler::LoadResourceCallback");
    DerefBackendDispatcher(std::exchange(callback.backendDispatcher, nullptr));
}

void APS5_VABI _ZN9Inspector31NetworkBackendDispatcherHandlerC2ERKS0_(void* self, const void* other) {
    Checked(static_cast<const HandlerBase*>(other), "null Inspector::NetworkBackendDispatcherHandler");
    Checked(static_cast<HandlerBase*>(self), "null Inspector::NetworkBackendDispatcherHandler").vptr = NetworkBackendDispatcherHandlerVtable.slots;
}

void APS5_VABI _ZN9Inspector31NetworkBackendDispatcherHandlerC2Ev(void* self) {
    Checked(static_cast<HandlerBase*>(self), "null Inspector::NetworkBackendDispatcherHandler").vptr = NetworkBackendDispatcherHandlerVtable.slots;
}

void APS5_VABI _ZN9Inspector31NetworkBackendDispatcherHandlerD0Ev(void* self) {
    GlobalDeletingDestructor(static_cast<HandlerBase*>(self));
}

}
