// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/page/LoggedInStatus.cpp
/*
 * Copyright (C) 2019 Apple Inc. All rights reserved.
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

#include "prx/libSceNKWebKit/include/LoggedInStatusExports.hpp"

#include "prx/libSceIcu/Properties.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/include/WtfValueExports.hpp"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace {

using NKWebKit::WebCoreAbi::ExceptionOrLoggedInStatus;
using NKWebKit::WebCoreAbi::LoggedInStatus;
using NKWebKit::WebCoreAbi::RegistrableDomain;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringView;
using AuthenticationType = LoggedInStatus::AuthenticationType;

constexpr double SecondsPerDay = 24 * 60 * 60;

enum ExceptionCode {
    InvalidCharacterError = 3,
    SyntaxError = 9,
    SecurityError = 14,
};

template<typename T>
T& Checked(T* pointer) {
    if (!pointer) throw std::invalid_argument("null WebCore::LoggedInStatus argument");
    return *pointer;
}

WTF::Seconds LongestTimeToLive(AuthenticationType authenticationType) {
    return {(authenticationType == AuthenticationType::Unmanaged ? 7 : 90) * SecondsPerDay};
}

bool IsSpaceOrNewline(char16_t unit) {
    constexpr std::int32_t whiteSpaceNeutral = 9;
    if (unit <= 0xff) return unit == u' ' || (unit >= u'\t' && unit <= u'\r');
    return u_charDirection_nid_postfix(unit) == whiteSpaceNeutral;
}

bool IsEmpty(const RegistrableDomain& domain) {
    constexpr std::string_view opaque = "nullOrigin";
    if (!domain.domain.impl || !domain.domain.impl->length) return true;
    const StringView name = NKWebKit::WtfAbi::ViewOf(domain.domain.impl);
    if (name.length != opaque.size()) return false;
    for (unsigned index = 0; index < name.length; ++index) {
        if (NKWebKit::WtfAbi::CodeUnitAt(name, index) != static_cast<unsigned char>(opaque[index])) return false;
    }
    return true;
}

bool HasSpaceOrNewline(const StringView& text) {
    for (unsigned index = 0; index < text.length; ++index) {
        if (IsSpaceOrNewline(NKWebKit::WtfAbi::CodeUnitAt(text, index))) return true;
    }
    return false;
}

void* Fail(void* result, ExceptionCode code, std::string_view message) {
    String text = _ZN3WTF10StringImpl6createEPKhj(reinterpret_cast<const unsigned char*>(message.data()), static_cast<unsigned>(message.size()));
    std::construct_at(static_cast<ExceptionOrLoggedInStatus*>(result), ExceptionOrLoggedInStatus{.exception = {code, std::exchange(text.impl, nullptr)}, .hasStatus = false});
    return result;
}

}  // namespace

extern "C" {

void* APS5_VABI _ZN7WebCore14LoggedInStatus6createERKNS_17RegistrableDomainERKN3WTF6StringENS0_19CredentialTokenTypeENS0_18AuthenticationTypeE(
    void* result, const RegistrableDomain* domain, const String* username, std::uint8_t tokenType, AuthenticationType authenticationType) {
    return _ZN7WebCore14LoggedInStatus6createERKNS_17RegistrableDomainERKN3WTF6StringENS0_19CredentialTokenTypeENS0_18AuthenticationTypeENS4_7SecondsE(
        result, domain, username, tokenType, authenticationType, LongestTimeToLive(authenticationType));
}

void* APS5_VABI _ZN7WebCore14LoggedInStatus6createERKNS_17RegistrableDomainERKN3WTF6StringENS0_19CredentialTokenTypeENS0_18AuthenticationTypeENS4_7SecondsE(
    void* result, const RegistrableDomain* domain, const String* username, std::uint8_t tokenType, AuthenticationType authenticationType,
    WTF::Seconds timeToLive) {
    if (!result) throw std::invalid_argument("null WebCore::LoggedInStatus result");
    if (IsEmpty(Checked(domain))) return Fail(result, SecurityError, "IsLoggedIn status can only be set for origins with a registrable domain.");
    if (!Checked(username).impl || !username->impl->length) return Fail(result, SyntaxError, "IsLoggedIn requires a non-empty username.");
    static_assert(LoggedInStatus::UsernameMaxLength == 64);
    if (username->impl->length > LoggedInStatus::UsernameMaxLength) return Fail(result, SyntaxError, "IsLoggedIn usernames cannot be longer than 64");
    if (HasSpaceOrNewline(NKWebKit::WtfAbi::ViewOf(username->impl)))
        return Fail(result, InvalidCharacterError, "IsLoggedIn usernames cannot contain whitespace or newlines.");
    auto status = std::make_unique<LoggedInStatus>();
    status->domain = *domain;
    status->username = *username;
    status->tokenType = tokenType;
    status->authenticationType = authenticationType;
    status->loggedInTime = _ZN3WTF8WallTime3nowEv();
    _ZN7WebCore14LoggedInStatus13setTimeToLiveEN3WTF7SecondsE(status.get(), timeToLive);
    std::construct_at(static_cast<ExceptionOrLoggedInStatus*>(result), ExceptionOrLoggedInStatus{.status = status.release(), .hasStatus = true});
    return result;
}

void APS5_VABI _ZN7WebCore14LoggedInStatus13setTimeToLiveEN3WTF7SecondsE(LoggedInStatus* self, WTF::Seconds timeToLive) {
    auto& status = Checked(self);
    status.timeToLive.m_value = std::min(timeToLive.m_value, LongestTimeToLive(status.authenticationType).m_value);
}

bool APS5_VABI _ZNK7WebCore14LoggedInStatus10hasExpiredEv(const LoggedInStatus* self) {
    const auto& status = Checked(self);
    return _ZN3WTF8WallTime3nowEv().m_value > status.loggedInTime.m_value + status.timeToLive.m_value;
}

WTF::WallTime APS5_VABI _ZNK7WebCore14LoggedInStatus6expiryEv(const LoggedInStatus* self) {
    const auto& status = Checked(self);
    return {_ZN3WTF8WallTime3nowEv().m_value + status.timeToLive.m_value};
}

}
