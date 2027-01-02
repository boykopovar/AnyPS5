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

/* Derived from Source/WebCore/platform/network/curl/CredentialCurl.cpp in WebKit-400.zip of https://www.playstation.com/en-us/oss/ps5/webkit/ */
/*
 * Copyright (C) 2021 Sony Interactive Entertainment Inc.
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

/* Derived from Source/WebCore/platform/network/curl/CertificateInfo.h in WebKit-400.zip of https://www.playstation.com/en-us/oss/ps5/webkit/ */
/*
 * Copyright (C) 2014 Apple Inc. All rights reserved.
 * Copyright (C) 2021 Sony Interactive Entertainment Inc.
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
#include "prx/libSceNKWebKit/include/CredentialBaseExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/NetworkLayout.hpp"
#include "prx/libSceNKWebKit/src/NetworkValueAbi.hpp"

#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace {

using NKWebKit::NetworkAbi::CertificateInfoSdk400;
using NKWebKit::NetworkAbi::Credential;
using NKWebKit::NetworkAbi::CredentialSdk400;
using NKWebKit::NetworkAbi::LegacyCertificate;
using NKWebKit::WebCoreAbi::CredentialBase;
using NKWebKit::WtfAbi::String;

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

const CredentialBase& Checked(const CredentialBase* self, const char* caller) {
    if (!self) throw std::invalid_argument("null WebCore::CredentialBase");
    RequireReadable(self, sizeof(*self), caller);
    return *self;
}

const String& Checked(const String* string, const char* caller) {
    if (!string) throw std::invalid_argument("null WTF::String");
    RequireReadable(string, sizeof(*string), caller);
    return *string;
}

bool IsEmpty(const String& string, const char* caller) {
    const auto* impl = ReadGuest(&string.impl, caller);
    return !impl || !ReadGuest(&impl->length, caller);
}

String NonNullEmpty(const String& string, const char* caller) {
    if (!IsEmpty(string, caller)) return string;
    return _ZN3WTF10StringImpl6createEPKhj(nullptr, 0);
}

void Construct(CredentialBase* self, const String& user, const String& password, std::uint32_t persistence, const char* caller) {
    if (!self) throw std::invalid_argument("null WebCore::CredentialBase");
    RequireWritable(self, sizeof(*self), caller);
    String userCopy = NonNullEmpty(user, caller);
    String passwordCopy = NonNullEmpty(password, caller);
    WriteGuest(&self->user.impl, userCopy.impl, caller);
    userCopy.impl = nullptr;
    WriteGuest(&self->password.impl, passwordCopy.impl, caller);
    passwordCopy.impl = nullptr;
    const auto value = static_cast<NKWebKit::WebCoreAbi::CredentialPersistence>(persistence);
    WriteGuest(&self->persistence, value, caller);
}

bool EqualBytes(const LegacyCertificate& a, const LegacyCertificate& b, const char* caller) {
    RequireReadable(&a, sizeof(a), caller);
    RequireReadable(&b, sizeof(b), caller);
    a.Check();
    b.Check();
    const auto aSize = ReadGuest(&a.size, caller);
    const auto bSize = ReadGuest(&b.size, caller);
    if (aSize != bSize) return false;
    if (!aSize) return true;
    const auto* aBuffer = ReadGuest(&a.buffer, caller);
    const auto* bBuffer = ReadGuest(&b.buffer, caller);
    RequireReadable(aBuffer, aSize, caller);
    RequireReadable(bBuffer, bSize, caller);
    return std::equal(aBuffer, aBuffer + aSize, bBuffer);
}

bool EqualCertificates(const CertificateInfoSdk400& a, const CertificateInfoSdk400& b, const char* caller) {
    RequireReadable(&a, sizeof(a), caller);
    RequireReadable(&b, sizeof(b), caller);
    const auto& left = a.certificateChain;
    const auto& right = b.certificateChain;
    left.Check();
    right.Check();
    if (ReadGuest(&a.verificationError, caller) != ReadGuest(&b.verificationError, caller)) return false;
    const auto leftSize = ReadGuest(&left.size, caller);
    const auto rightSize = ReadGuest(&right.size, caller);
    if (leftSize != rightSize) return false;
    const auto* leftBuffer = ReadGuest(&left.buffer, caller);
    const auto* rightBuffer = ReadGuest(&right.buffer, caller);
    for (std::size_t index = 0; index < leftSize; ++index) {
        if (!EqualBytes(leftBuffer[index], rightBuffer[index], caller)) return false;
    }
    return EqualBytes(a.privateKey, b.privateKey, caller) &&
        _ZN3WTF5equalEPKNS_10StringImplES2_(ReadGuest(&a.privateKeyPassword.impl, caller), ReadGuest(&b.privateKeyPassword.impl, caller));
}

bool EqualPlatformParts(const CredentialBase& a, const CredentialBase& b, const char* caller) {
    return NKWebKit::NetworkAbi::WithNetworkLayout<Credential, CredentialSdk400, Credential, Credential>([&]<typename Layout>(std::type_identity<Layout>) {
        if constexpr (requires { &Layout::certificateInfo; }) {
            RequireReadable(&a, sizeof(Layout), caller);
            RequireReadable(&b, sizeof(Layout), caller);
            const auto& left = reinterpret_cast<const Layout&>(a).certificateInfo;
            const auto& right = reinterpret_cast<const Layout&>(b).certificateInfo;
            const bool leftHasValue = ReadGuest(&left.hasValue, caller);
            const bool rightHasValue = ReadGuest(&right.hasValue, caller);
            if (!leftHasValue || !rightHasValue) return leftHasValue == rightHasValue;
            return EqualCertificates(left.value, right.value, caller);
        }
        return true;
    });
}

}

extern "C" {

bool APS5_VABI _ZN7WebCore14CredentialBase7compareERKNS_10CredentialES3_(const CredentialBase* a, const CredentialBase* b) {
    const char* const caller = __func__;
    const auto& left = Checked(a, caller);
    const auto& right = Checked(b, caller);
    if (ReadGuest(&left.persistence, caller) != ReadGuest(&right.persistence, caller)) return false;
    if (!_ZN3WTF5equalEPKNS_10StringImplES2_(ReadGuest(&left.user.impl, caller), ReadGuest(&right.user.impl, caller))) return false;
    return _ZN3WTF5equalEPKNS_10StringImplES2_(ReadGuest(&left.password.impl, caller), ReadGuest(&right.password.impl, caller)) && EqualPlatformParts(left, right, caller);
}

void APS5_VABI _ZN7WebCore14CredentialBaseC1ERKN3WTF6StringES4_NS_21CredentialPersistenceE(CredentialBase* self, const String* user, const String* password, std::uint32_t persistence) {
    const char* const caller = __func__;
    Construct(self, Checked(user, caller), Checked(password, caller), persistence, caller);
}

void APS5_VABI _ZN7WebCore14CredentialBaseC1Ev(CredentialBase* self) {
    const char* const caller = __func__;
    Construct(self, String(), String(), NKWebKit::WebCoreAbi::CredentialPersistenceNone, caller);
}

void APS5_VABI _ZN7WebCore14CredentialBaseC2ERKN3WTF6StringES4_NS_21CredentialPersistenceE(CredentialBase* self, const String* user, const String* password, std::uint32_t persistence) {
    const char* const caller = __func__;
    Construct(self, Checked(user, caller), Checked(password, caller), persistence, caller);
}

void APS5_VABI _ZN7WebCore14CredentialBaseC2Ev(CredentialBase* self) {
    const char* const caller = __func__;
    Construct(self, String(), String(), NKWebKit::WebCoreAbi::CredentialPersistenceNone, caller);
}

bool APS5_VABI _ZNK7WebCore14CredentialBase11hasPasswordEv(const CredentialBase* self) {
    const char* const caller = __func__;
    return !IsEmpty(Checked(self, caller).password, caller);
}

std::uint32_t APS5_VABI _ZNK7WebCore14CredentialBase11persistenceEv(const CredentialBase* self) {
    const char* const caller = __func__;
    return ReadGuest(&Checked(self, caller).persistence, caller);
}

const String& APS5_VABI _ZNK7WebCore14CredentialBase4userEv(const CredentialBase* self) {
    const char* const caller = __func__;
    return Checked(self, caller).user;
}

bool APS5_VABI _ZNK7WebCore14CredentialBase7isEmptyEv(const CredentialBase* self) {
    const char* const caller = __func__;
    const auto& credential = Checked(self, caller);
    return IsEmpty(credential.user, caller) && IsEmpty(credential.password, caller);
}

const String& APS5_VABI _ZNK7WebCore14CredentialBase8passwordEv(const CredentialBase* self) {
    const char* const caller = __func__;
    return Checked(self, caller).password;
}

}
