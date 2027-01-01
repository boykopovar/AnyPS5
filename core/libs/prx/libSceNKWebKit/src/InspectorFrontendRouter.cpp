// Derived from Sony PS5 WebKit 11.x revision 80f77e94c6, Source/JavaScriptCore/inspector/InspectorFrontendRouter.cpp
/*
 * Copyright (C) 2015 Apple Inc. All rights reserved.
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

// Derived from Sony PS5 WebKit 11.x revision 80f77e94c6, Source/JavaScriptCore/inspector/InspectorFrontendRouter.h
/*
 * Copyright (C) 2015 Apple Inc. All rights reserved.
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

// Derived from Sony PS5 WebKit 11.x revision 80f77e94c6, Source/JavaScriptCore/inspector/InspectorFrontendChannel.h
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

#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libSceNKWebKit/include/InspectorFrontendRouterExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"

#include <atomic>
#include <cerrno>
#include <cstddef>
#include <limits>
#include <stdexcept>

namespace {

using NKWebKit::InspectorAbi::ConnectionType;
using NKWebKit::InspectorAbi::FrontendChannel;
using NKWebKit::InspectorAbi::FrontendRouter;
using NKWebKit::InspectorAbi::FrontendRouterRef;
using NKWebKit::WtfAbi::String;

constexpr unsigned InlineCapacity = 2;
constexpr unsigned MinimumCapacity = 16;
constexpr std::size_t MaximumCapacity = std::numeric_limits<unsigned>::max() / sizeof(FrontendChannel*);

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

void RequireReadable(const void* source, std::size_t size, const char* caller) {
    if (!size) return;
    const ErrnoGuard saved;
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, size);
    if (!GuestReadable_nid_no_patch(source, size))
        GuestFault_nid_no_patch(caller);
}

void RequireWritable(void* destination, std::size_t size, const char* caller) {
    const ErrnoGuard saved;
    const GuestArena::HostWrite guard(destination, size);
    if (!guard.Open() || !GuestWritable_nid_no_patch(destination, size))
        GuestFault_nid_no_patch(caller);
}

FrontendRouter& Checked(FrontendRouter* self, const char* caller) {
    if (!self) throw std::invalid_argument("null Inspector::FrontendRouter");
    RequireWritable(self, sizeof(*self), caller);
    return *self;
}

const FrontendRouter& Checked(const FrontendRouter* self, const char* caller) {
    if (!self) throw std::invalid_argument("null Inspector::FrontendRouter");
    RequireReadable(self, sizeof(*self), caller);
    return *self;
}

FrontendChannel& CheckedConnection(FrontendChannel* connection, const char* caller) {
    if (!connection) throw std::invalid_argument("null Inspector::FrontendChannel");
    RequireReadable(connection, sizeof(*connection), caller);
    return *connection;
}

ConnectionType ConnectionTypeOf(FrontendChannel& connection, const char* caller) {
    const void* const* const vtable = ReadGuest(&connection.vtable, caller);
    const void* const entry = ReadGuest(&vtable[2], caller);
    using Function = ConnectionType (APS5_VABI*)(const FrontendChannel*);
    return reinterpret_cast<Function>(const_cast<void*>(entry))(&connection);
}

void SendMessageToFrontend(FrontendChannel& connection, const String* message, const char* caller) {
    const void* const* const vtable = ReadGuest(&connection.vtable, caller);
    const void* const entry = ReadGuest(&vtable[3], caller);
    using Function = void (APS5_VABI*)(FrontendChannel*, const String*);
    reinterpret_cast<Function>(const_cast<void*>(entry))(&connection, message);
}

bool Contains(const FrontendRouter& router, const FrontendChannel* connection, const char* caller) {
    const unsigned size = ReadGuest(&router.size, caller);
    FrontendChannel* const* const buffer = ReadGuest(&router.buffer, caller);
    for (unsigned i = 0; i < size; ++i) {
        if (ReadGuest(&buffer[i], caller) == connection) return true;
    }
    return false;
}

void Grow(FrontendRouter& router, const char* caller) {
    const std::size_t capacity = ReadGuest(&router.capacity, caller);
    const unsigned size = ReadGuest(&router.size, caller);
    const std::size_t grown = capacity + capacity / 4 + 1;
    const std::size_t minimum = grown < MinimumCapacity ? MinimumCapacity : grown;
    const std::size_t needed = static_cast<std::size_t>(size) + 1;
    const std::size_t newCapacity = minimum < needed ? needed : minimum;
    if (newCapacity > MaximumCapacity) throw std::length_error("Inspector::FrontendRouter connection capacity");
    FrontendChannel** const oldBuffer = ReadGuest(&router.buffer, caller);
    auto** newBuffer = static_cast<FrontendChannel**>(_ZN3WTF10fastMallocEm(newCapacity * sizeof(FrontendChannel*)));
    for (unsigned i = 0; i < size; ++i) WriteGuest(&newBuffer[i], ReadGuest(&oldBuffer[i], caller), caller);
    if (oldBuffer != router.inlineBuffer) _ZN3WTF8fastFreeEPv(oldBuffer);
    WriteGuest(&router.buffer, newBuffer, caller);
    WriteGuest(&router.capacity, static_cast<unsigned>(newCapacity), caller);
}

void Append(FrontendRouter& router, FrontendChannel* connection, const char* caller) {
    unsigned size = ReadGuest(&router.size, caller);
    if (size == ReadGuest(&router.capacity, caller)) Grow(router, caller);
    FrontendChannel** const buffer = ReadGuest(&router.buffer, caller);
    WriteGuest(&buffer[size], connection, caller);
    WriteGuest(&router.size, size + 1, caller);
}

void RemoveFirst(FrontendRouter& router, const FrontendChannel* connection, const char* caller) {
    const unsigned size = ReadGuest(&router.size, caller);
    FrontendChannel** const buffer = ReadGuest(&router.buffer, caller);
    for (unsigned i = 0; i < size; ++i) {
        if (ReadGuest(&buffer[i], caller) != connection) continue;
        for (unsigned j = i + 1; j < size; ++j) WriteGuest(&buffer[j - 1], ReadGuest(&buffer[j], caller), caller);
        WriteGuest(&router.size, size - 1, caller);
        return;
    }
}

void CheckChannels(const FrontendRouter& router, const char* caller) {
    const unsigned size = ReadGuest(&router.size, caller);
    FrontendChannel* const* const buffer = ReadGuest(&router.buffer, caller);
    for (unsigned i = 0; i < size; ++i) CheckedConnection(ReadGuest(&buffer[i], caller), caller);
}

void Clear(FrontendRouter& router, const char* caller) {
    FrontendChannel** const oldBuffer = ReadGuest(&router.buffer, caller);
    if (oldBuffer != router.inlineBuffer) _ZN3WTF8fastFreeEPv(oldBuffer);
    FrontendChannel** const inlineBuffer = router.inlineBuffer;
    WriteGuest(&router.buffer, inlineBuffer, caller);
    WriteGuest(&router.capacity, InlineCapacity, caller);
    WriteGuest(&router.size, 0u, caller);
}

void Construct(FrontendRouter& router, const char* caller) {
    WriteGuest(&router.refCount, 1u, caller);
    FrontendChannel** const inlineBuffer = router.inlineBuffer;
    WriteGuest(&router.buffer, inlineBuffer, caller);
    WriteGuest(&router.capacity, InlineCapacity, caller);
    WriteGuest(&router.size, 0u, caller);
}

void Destroy(FrontendRouter& router, const char* caller) {
    FrontendChannel** const buffer = ReadGuest(&router.buffer, caller);
    if (buffer != router.inlineBuffer) _ZN3WTF8fastFreeEPv(buffer);
}

void Release(FrontendRouter* router) {
    if (!router) return;
    const char* const caller = __func__;
    {
        const ErrnoGuard saved;
        const GuestArena::HostWrite guard(&router->refCount, sizeof(router->refCount));
        if (!guard.Open() || !GuestWritable_nid_no_patch(&router->refCount, sizeof(router->refCount)))
            GuestFault_nid_no_patch(caller);
        std::atomic_ref<unsigned> refCount(router->refCount);
        if (refCount.fetch_sub(1, std::memory_order_acq_rel) != 1) return;
    }
    Destroy(*router, caller);
    _ZN3WTF8fastFreeEPv(router);
}

}

namespace NKWebKit::InspectorAbi {

FrontendRouterRef::~FrontendRouterRef() {
    Release(ptr);
}

}

extern "C" {

FrontendRouterRef APS5_VABI _ZN9Inspector14FrontendRouter6createEv() {
    auto* router = static_cast<FrontendRouter*>(_ZN3WTF10fastMallocEm(sizeof(FrontendRouter)));
    Construct(*router, __func__);
    return FrontendRouterRef(router);
}

void APS5_VABI _ZN9Inspector14FrontendRouterC1Ev(FrontendRouter* self) {
    const char* const caller = __func__;
    Construct(Checked(self, caller), caller);
}

void APS5_VABI _ZN9Inspector14FrontendRouterC2Ev(FrontendRouter* self) {
    const char* const caller = __func__;
    Construct(Checked(self, caller), caller);
}

void APS5_VABI _ZN9Inspector14FrontendRouterD1Ev(FrontendRouter* self) {
    const char* const caller = __func__;
    Destroy(Checked(self, caller), caller);
}

void APS5_VABI _ZN9Inspector14FrontendRouterD2Ev(FrontendRouter* self) {
    const char* const caller = __func__;
    Destroy(Checked(self, caller), caller);
}

void APS5_VABI _ZN9Inspector14FrontendRouter15connectFrontendERNS_15FrontendChannelE(FrontendRouter* self, FrontendChannel* connection) {
    const char* const caller = __func__;
    FrontendRouter& router = Checked(self, caller);
    FrontendChannel& channel = CheckedConnection(connection, caller);
    if (Contains(router, &channel, caller)) return;
    Append(router, &channel, caller);
}

void APS5_VABI _ZN9Inspector14FrontendRouter18disconnectFrontendERNS_15FrontendChannelE(FrontendRouter* self, FrontendChannel* connection) {
    const char* const caller = __func__;
    FrontendRouter& router = Checked(self, caller);
    FrontendChannel& channel = CheckedConnection(connection, caller);
    if (!Contains(router, &channel, caller)) return;
    RemoveFirst(router, &channel, caller);
}

void APS5_VABI _ZN9Inspector14FrontendRouter22disconnectAllFrontendsEv(FrontendRouter* self) {
    const char* const caller = __func__;
    Clear(Checked(self, caller), caller);
}

bool APS5_VABI _ZNK9Inspector14FrontendRouter12hasFrontendsEv(const FrontendRouter* self) {
    const char* const caller = __func__;
    return ReadGuest(&Checked(self, caller).size, caller) != 0;
}

bool APS5_VABI _ZNK9Inspector14FrontendRouter16hasLocalFrontendEv(const FrontendRouter* self) {
    const char* const caller = __func__;
    const FrontendRouter& router = Checked(self, caller);
    CheckChannels(router, caller);
    FrontendChannel* const* const buffer = ReadGuest(&router.buffer, caller);
    const unsigned size = ReadGuest(&router.size, caller);
    for (unsigned i = 0; i < size; ++i) {
        if (ConnectionTypeOf(CheckedConnection(ReadGuest(&buffer[i], caller), caller), caller) == ConnectionType::Local) return true;
    }
    return false;
}

bool APS5_VABI _ZNK9Inspector14FrontendRouter17hasRemoteFrontendEv(const FrontendRouter* self) {
    const char* const caller = __func__;
    const FrontendRouter& router = Checked(self, caller);
    CheckChannels(router, caller);
    FrontendChannel* const* const buffer = ReadGuest(&router.buffer, caller);
    const unsigned size = ReadGuest(&router.size, caller);
    for (unsigned i = 0; i < size; ++i) {
        if (ConnectionTypeOf(CheckedConnection(ReadGuest(&buffer[i], caller), caller), caller) == ConnectionType::Remote) return true;
    }
    return false;
}

void APS5_VABI _ZNK9Inspector14FrontendRouter9sendEventERKN3WTF6StringE(const FrontendRouter* self, const String* message) {
    const char* const caller = __func__;
    const FrontendRouter& router = Checked(self, caller);
    CheckChannels(router, caller);
    FrontendChannel* const* const buffer = ReadGuest(&router.buffer, caller);
    const unsigned size = ReadGuest(&router.size, caller);
    for (unsigned i = 0; i < size; ++i)
        SendMessageToFrontend(CheckedConnection(ReadGuest(&buffer[i], caller), caller), message, caller);
}

void APS5_VABI _ZNK9Inspector14FrontendRouter12sendResponseERKN3WTF6StringE(const FrontendRouter* self, const String* message) {
    const char* const caller = __func__;
    const FrontendRouter& router = Checked(self, caller);
    CheckChannels(router, caller);
    FrontendChannel* const* const buffer = ReadGuest(&router.buffer, caller);
    const unsigned size = ReadGuest(&router.size, caller);
    for (unsigned i = 0; i < size; ++i)
        SendMessageToFrontend(CheckedConnection(ReadGuest(&buffer[i], caller), caller), message, caller);
}

}
