// Derived from Source/WebCore/platform/network/AuthenticationChallengeBase.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
// Derived from Source/WebCore/platform/network/curl/AuthenticationChallenge.h@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
// Derived from Source/WebCore/platform/network/curl/AuthenticationChallengeCurl.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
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

#include "prx/libSceNKWebKit/include/AuthenticationChallengeExports.hpp"

#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/NetworkLayout.hpp"
#include "prx/libSceNKWebKit/src/NetworkValueAbi.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <cerrno>
#include <stdexcept>
#include <type_traits>

namespace {

using NKWebKit::NetworkAbi::AuthenticationChallenge;
using NKWebKit::NetworkAbi::AuthenticationChallenge616;
using NKWebKit::NetworkAbi::AuthenticationChallengeSdk400;
using NKWebKit::NetworkAbi::LegacyAuthenticationChallenge;

template<typename Challenge>
Challenge* RequireNonNull(Challenge* self) {
    if (!self) throw std::invalid_argument("null WebCore::AuthenticationChallenge");
    return self;
}

template<typename T>
T ReadGuest(const T* source, const char* caller) {
    T value{};
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(&value, source, sizeof(value));
    errno = savedErrno;
    if (!copied) GuestFault_nid_no_patch(caller);
    return value;
}

template<typename Operation>
decltype(auto) WithProgramChallenge(Operation operation) {
    return NKWebKit::NetworkAbi::WithNetworkLayout<LegacyAuthenticationChallenge, AuthenticationChallengeSdk400, AuthenticationChallenge, AuthenticationChallenge616>(operation);
}

}  // namespace

extern "C" {

bool APS5_VABI _ZNK7WebCore27AuthenticationChallengeBase6isNullEv(const void* self) {
    return ReadGuest(RequireNonNull(static_cast<const unsigned char*>(self)), __func__) != 0;
}

void APS5_VABI _ZN7WebCore27AuthenticationChallengeBase7nullifyEv(void* self) {
    constexpr unsigned char isNull = 1;
    RequireNonNull(static_cast<unsigned char*>(self));
    const int savedErrno = errno;
    const GuestArena::HostWrite guard(self, sizeof(isNull));
    const bool writable = guard.Open() && GuestWritable_nid_no_patch(self, sizeof(isNull));
    errno = savedErrno;
    if (!writable) throw std::invalid_argument("unwritable WebCore::AuthenticationChallenge");
    if (!GuestCopyOut_nid_no_patch(self, &isNull, sizeof(isNull)))
        throw std::invalid_argument("unwritable WebCore::AuthenticationChallenge");
}

void* APS5_VABI _ZNK7WebCore23AuthenticationChallenge20authenticationClientEv(const void* self) {
    if (!self) return nullptr;
    const char* const caller = __func__;
    return WithProgramChallenge([self, caller]<typename Challenge>(std::type_identity<Challenge>) -> void* {
        const auto* const challenge = static_cast<const Challenge*>(self);
        if constexpr (requires { challenge->authenticationClient; }) return ReadGuest(&challenge->authenticationClient.ptr, caller);
        return nullptr;
    });
}

bool APS5_VABI _ZN7WebCore23AuthenticationChallenge15platformCompareERKS0_S2_(const void* a, const void* b) {
    const char* const caller = __func__;
    return WithProgramChallenge([a, b, caller]<typename Challenge>(std::type_identity<Challenge>) {
        const auto* const left = RequireNonNull(static_cast<const Challenge*>(a));
        const auto* const right = RequireNonNull(static_cast<const Challenge*>(b));
        if (ReadGuest(&left->isForMainResource, caller) != ReadGuest(&right->isForMainResource, caller)) return false;
        if (ReadGuest(&left->isInMainFrame, caller) != ReadGuest(&right->isInMainFrame, caller)) return false;
        return _ZN3WTF5equalEPKNS_10StringImplES2_(ReadGuest(&left->requestURL.value.impl, caller), ReadGuest(&right->requestURL.value.impl, caller));
    });
}

}
