/* Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/network/AuthenticationChallengeBase.cpp */
/* Derived from Source/WebCore/platform/network/curl/AuthenticationChallenge.h in WebKit-300.zip, WebKit-400.zip and WebKit-800.zip of https://www.playstation.com/en-us/oss/ps5/webkit/ */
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
/*
 * Copyright (C) 2007 Apple Inc.  All rights reserved.
 * Copyright (C) 2018 Sony Interactive Entertainment Inc.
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
#include "prx/libSceNKWebKit/include/FieldGettersExports.hpp"
#include "prx/libSceNKWebKit/include/NetworkValueExports.hpp"

#include "prx/libSceNKWebKit/src/NetworkLayout.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <type_traits>

namespace {

using NKWebKit::NetworkAbi::AuthenticationChallenge;
using NKWebKit::NetworkAbi::AuthenticationChallenge616;
using NKWebKit::NetworkAbi::AuthenticationChallengeBase;
using NKWebKit::NetworkAbi::AuthenticationChallengeBase616;
using NKWebKit::NetworkAbi::AuthenticationChallengeBaseSdk400;
using NKWebKit::NetworkAbi::AuthenticationChallengeSdk400;
using NKWebKit::NetworkAbi::LegacyAuthenticationChallenge;
using NKWebKit::NetworkAbi::LegacyAuthenticationChallengeBase;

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

template<typename Challenge>
Challenge& Checked(Challenge* challenge, const char* caller) {
    if (!challenge) throw std::invalid_argument("null WebCore::AuthenticationChallenge");
    if constexpr (std::is_const_v<Challenge>)
        RequireReadable(challenge, sizeof(*challenge), caller);
    else
        RequireWritable(challenge, sizeof(*challenge), caller);
    return *challenge;
}

template<typename Operation>
decltype(auto) WithProgramBase(const void* self, const char* caller, Operation operation) {
    return NKWebKit::NetworkAbi::WithNetworkLayout<LegacyAuthenticationChallengeBase, AuthenticationChallengeBaseSdk400, AuthenticationChallengeBase, AuthenticationChallengeBase616>([&]<typename Challenge>(std::type_identity<Challenge>) {
        return operation(Checked(static_cast<const Challenge*>(self), caller));
    });
}

void ConstructBase(void* self, const char* caller) {
    NKWebKit::NetworkAbi::WithNetworkLayout<LegacyAuthenticationChallengeBase, AuthenticationChallengeBaseSdk400, AuthenticationChallengeBase, AuthenticationChallengeBase616>([&]<typename Challenge>(std::type_identity<Challenge>) {
        std::construct_at(&Checked(static_cast<Challenge*>(self), caller));
    });
}

template<typename Operation>
void WithProgramChallenge(void* self, const char* caller, Operation operation) {
    NKWebKit::NetworkAbi::WithNetworkLayout<LegacyAuthenticationChallenge, AuthenticationChallengeSdk400, AuthenticationChallenge, AuthenticationChallenge616>([&]<typename Challenge>(std::type_identity<Challenge>) {
        operation(Checked(static_cast<Challenge*>(self), caller));
    });
}

void Construct(void* self, const char* caller) {
    WithProgramChallenge(self, caller, [](auto& challenge) { std::construct_at(&challenge); });
}

void Copy(void* self, const void* other, const char* caller) {
    WithProgramChallenge(self, caller, [other, caller]<typename Challenge>(Challenge& challenge) {
        std::construct_at(&challenge, Checked(static_cast<const Challenge*>(other), caller));
    });
}

void Destroy(void* self, const char* caller) {
    WithProgramChallenge(self, caller, [](auto& challenge) { std::destroy_at(&challenge); });
}

}  // namespace

extern "C" {

void APS5_VABI _ZN7WebCore27AuthenticationChallengeBaseC1Ev(void* self) {
    ConstructBase(self, __func__);
}

void APS5_VABI _ZN7WebCore27AuthenticationChallengeBaseC2Ev(void* self) {
    ConstructBase(self, __func__);
}

void* APS5_VABI _ZNK7WebCore27AuthenticationChallengeBase15protectionSpaceEv(const void* self) {
    return WithProgramBase(self, __func__, [](const auto& challenge) -> void* { return const_cast<void*>(static_cast<const void*>(&challenge.protectionSpace)); });
}

void* APS5_VABI _ZNK7WebCore27AuthenticationChallengeBase18proposedCredentialEv(const void* self) {
    return WithProgramBase(self, __func__, [](const auto& challenge) -> void* { return const_cast<void*>(static_cast<const void*>(&challenge.proposedCredential)); });
}

std::uint32_t APS5_VABI _ZNK7WebCore27AuthenticationChallengeBase20previousFailureCountEv(const void* self) {
    const char* const caller = __func__;
    return WithProgramBase(self, caller, [caller](const auto& challenge) { return ReadGuest(&challenge.previousFailureCount, caller); });
}

void* APS5_VABI _ZNK7WebCore27AuthenticationChallengeBase15failureResponseEv(const void* self) {
    return WithProgramBase(self, __func__, [](const auto& challenge) -> void* { return const_cast<void*>(static_cast<const void*>(&challenge.failureResponse)); });
}

void* APS5_VABI _ZNK7WebCore27AuthenticationChallengeBase5errorEv(const void* self) {
    return WithProgramBase(self, __func__, [](const auto& challenge) -> void* { return const_cast<void*>(static_cast<const void*>(&challenge.error)); });
}

void APS5_VABI _ZN7WebCore23AuthenticationChallengeC1Ev(void* self) {
    Construct(self, __func__);
}

void APS5_VABI _ZN7WebCore23AuthenticationChallengeC2Ev(void* self) {
    Construct(self, __func__);
}

void APS5_VABI _ZN7WebCore23AuthenticationChallengeC1ERKS0_(void* self, const void* other) {
    Copy(self, other, __func__);
}

void APS5_VABI _ZN7WebCore23AuthenticationChallengeC2ERKS0_(void* self, const void* other) {
    Copy(self, other, __func__);
}

void* APS5_VABI _ZN7WebCore23AuthenticationChallengeaSERKS0_(void* self, const void* other) {
    const char* const caller = __func__;
    WithProgramChallenge(self, caller, [other, caller]<typename Challenge>(Challenge& challenge) {
        challenge = Checked(static_cast<const Challenge*>(other), caller);
    });
    return self;
}

void APS5_VABI _ZN7WebCore23AuthenticationChallengeD1Ev(void* self) {
    Destroy(self, __func__);
}

void APS5_VABI _ZN7WebCore23AuthenticationChallengeD2Ev(void* self) {
    Destroy(self, __func__);
}

}
