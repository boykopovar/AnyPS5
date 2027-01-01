// Derived from Source/WebCore/platform/network/ProtectionSpaceBase.cpp@73a35b43be7ae44c084885bd3fa4b403e59723c8
/*
 * Copyright (C) 2007 Apple Inc.  All rights reserved.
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

#include "prx/libSceNKWebKit/include/LegacyProtectionSpaceBaseExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <cerrno>
#include <cstdint>
#include <stdexcept>
#include <utility>

namespace {

using NKWebKit::WebCoreAbi::LegacyProtectionSpaceBase;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringImpl;

constexpr std::uint32_t ServerHTTP = 1;
constexpr std::uint32_t AuthenticationSchemeDefault = 1;

const LegacyProtectionSpaceBase* RequireSpace(const LegacyProtectionSpaceBase* self) {
    if (!self) throw std::invalid_argument("null WebCore::ProtectionSpaceBase");
    return self;
}

template <typename T>
T CopyInField(const T* source, const char* function) {
    T value{};
    const int savedErrno = errno;
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, sizeof(value));
    const bool copied = GuestReadable_nid_no_patch(source, sizeof(value)) && GuestCopyIn_nid_no_patch(&value, source, sizeof(value));
    errno = savedErrno;
    if (!copied) GuestFault_nid_no_patch(function);
    return value;
}

void RequireReadableField(const void* source, std::size_t size, const char* function) {
    const int savedErrno = errno;
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, size);
    const bool readable = GuestReadable_nid_no_patch(source, size);
    errno = savedErrno;
    if (!readable) GuestFault_nid_no_patch(function);
}

StringImpl* CopyInString(const String* string, const char* function) {
    StringImpl* impl = nullptr;
    const int savedErrno = errno;
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(string, sizeof(impl));
    const bool copied = GuestReadable_nid_no_patch(string, sizeof(impl)) && GuestCopyIn_nid_no_patch(&impl, string, sizeof(impl));
    errno = savedErrno;
    if (!copied) GuestFault_nid_no_patch(function);
    return impl;
}

StringImpl CopyInImpl(const StringImpl* impl, const char* function) {
    StringImpl value{};
    const int savedErrno = errno;
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(impl, sizeof(value));
    const bool copied = GuestReadable_nid_no_patch(impl, sizeof(value)) && GuestCopyIn_nid_no_patch(&value, impl, sizeof(value));
    errno = savedErrno;
    if (!copied) GuestFault_nid_no_patch(function);
    return value;
}

void RetainImpl(StringImpl* impl, unsigned refCount, const char* function) {
    const unsigned retained = refCount + 2;
    const int savedErrno = errno;
    const GuestArena::HostWrite guard(impl, sizeof(retained));
    const bool copied = guard.Open() && GuestWritable_nid_no_patch(impl, sizeof(retained)) && GuestCopyOut_nid_no_patch(impl, &retained, sizeof(retained));
    errno = savedErrno;
    if (!copied) GuestFault_nid_no_patch(function);
}

void RequireWritableSpace(LegacyProtectionSpaceBase* self, const char* function) {
    const int savedErrno = errno;
    const GuestArena::HostWrite guard(self, sizeof(LegacyProtectionSpaceBase));
    const bool writable = guard.Open() && GuestWritable_nid_no_patch(self, sizeof(LegacyProtectionSpaceBase));
    errno = savedErrno;
    if (!writable) GuestFault_nid_no_patch(function);
}

void CopyOutSpace(LegacyProtectionSpaceBase* self, const LegacyProtectionSpaceBase& space, const char* function) {
    const int savedErrno = errno;
    const GuestArena::HostWrite guard(self, sizeof(space));
    const bool writable = guard.Open() && GuestWritable_nid_no_patch(self, sizeof(space));
    const bool copied = writable
        && GuestCopyOut_nid_no_patch(&self->host.impl, &space.host.impl, sizeof(space.host.impl))
        && GuestCopyOut_nid_no_patch(&self->port, &space.port, sizeof(space.port))
        && GuestCopyOut_nid_no_patch(&self->serverType, &space.serverType, sizeof(space.serverType))
        && GuestCopyOut_nid_no_patch(&self->realm.impl, &space.realm.impl, sizeof(space.realm.impl))
        && GuestCopyOut_nid_no_patch(&self->authenticationScheme, &space.authenticationScheme, sizeof(space.authenticationScheme))
        && GuestCopyOut_nid_no_patch(&self->isHashTableDeletedValue, &space.isHashTableDeletedValue, sizeof(space.isHashTableDeletedValue));
    errno = savedErrno;
    if (!copied) GuestFault_nid_no_patch(function);
}

String NonNullEmpty(StringImpl* impl, const char* function) {
    if (impl) {
        const StringImpl header = CopyInImpl(impl, function);
        if (header.length) {
            RetainImpl(impl, header.refCount, function);
            String retained;
            retained.impl = impl;
            return retained;
        }
    }
    return _ZN3WTF10StringImpl6createEPKhj(nullptr, 0);
}

void Construct(LegacyProtectionSpaceBase* self, StringImpl* host, std::int32_t port, std::uint32_t serverType, StringImpl* realm, std::uint32_t authenticationScheme, const char* function) {
    if (!self) throw std::invalid_argument("null WebCore::ProtectionSpaceBase");
    RequireWritableSpace(self, function);
    String hostCopy = NonNullEmpty(host, function);
    String realmCopy = NonNullEmpty(realm, function);
    LegacyProtectionSpaceBase space{};
    space.host.impl = std::exchange(hostCopy.impl, nullptr);
    space.port = port;
    space.serverType = serverType;
    space.realm.impl = std::exchange(realmCopy.impl, nullptr);
    space.authenticationScheme = authenticationScheme;
    space.isHashTableDeletedValue = false;
    CopyOutSpace(self, space, function);
    space.host.impl = nullptr;
    space.realm.impl = nullptr;
}

}

extern "C" {

void APS5_VABI _ZN7WebCore19ProtectionSpaceBaseC1Ev(LegacyProtectionSpaceBase* self) {
    Construct(self, nullptr, 0, ServerHTTP, nullptr, AuthenticationSchemeDefault, __func__);
}

void APS5_VABI _ZN7WebCore19ProtectionSpaceBaseC2Ev(LegacyProtectionSpaceBase* self) {
    Construct(self, nullptr, 0, ServerHTTP, nullptr, AuthenticationSchemeDefault, __func__);
}

void APS5_VABI _ZN7WebCore19ProtectionSpaceBaseC1ERKN3WTF6StringEiNS_25ProtectionSpaceServerTypeES4_NS_35ProtectionSpaceAuthenticationSchemeE(LegacyProtectionSpaceBase* self, const String* host, std::int32_t port, std::uint32_t serverType, const String* realm, std::uint32_t authenticationScheme) {
    if (!host) throw std::invalid_argument("null WTF::String");
    StringImpl* hostImpl = CopyInString(host, __func__);
    if (!realm) throw std::invalid_argument("null WTF::String");
    StringImpl* realmImpl = CopyInString(realm, __func__);
    Construct(self, hostImpl, port, serverType, realmImpl, authenticationScheme, __func__);
}

void APS5_VABI _ZN7WebCore19ProtectionSpaceBaseC2ERKN3WTF6StringEiNS_25ProtectionSpaceServerTypeES4_NS_35ProtectionSpaceAuthenticationSchemeE(LegacyProtectionSpaceBase* self, const String* host, std::int32_t port, std::uint32_t serverType, const String* realm, std::uint32_t authenticationScheme) {
    if (!host) throw std::invalid_argument("null WTF::String");
    StringImpl* hostImpl = CopyInString(host, __func__);
    if (!realm) throw std::invalid_argument("null WTF::String");
    StringImpl* realmImpl = CopyInString(realm, __func__);
    Construct(self, hostImpl, port, serverType, realmImpl, authenticationScheme, __func__);
}

const String& APS5_VABI _ZNK7WebCore19ProtectionSpaceBase4hostEv(const LegacyProtectionSpaceBase* self) {
    const LegacyProtectionSpaceBase* space = RequireSpace(self);
    RequireReadableField(&space->host, sizeof(space->host), __func__);
    return space->host;
}

std::int32_t APS5_VABI _ZNK7WebCore19ProtectionSpaceBase4portEv(const LegacyProtectionSpaceBase* self) {
    return CopyInField(&RequireSpace(self)->port, __func__);
}

std::uint32_t APS5_VABI _ZNK7WebCore19ProtectionSpaceBase10serverTypeEv(const LegacyProtectionSpaceBase* self) {
    return CopyInField(&RequireSpace(self)->serverType, __func__);
}

const String& APS5_VABI _ZNK7WebCore19ProtectionSpaceBase5realmEv(const LegacyProtectionSpaceBase* self) {
    const LegacyProtectionSpaceBase* space = RequireSpace(self);
    RequireReadableField(&space->realm, sizeof(space->realm), __func__);
    return space->realm;
}

std::uint32_t APS5_VABI _ZNK7WebCore19ProtectionSpaceBase20authenticationSchemeEv(const LegacyProtectionSpaceBase* self) {
    return CopyInField(&RequireSpace(self)->authenticationScheme, __func__);
}

}
