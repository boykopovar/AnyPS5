// Derived from WebKit/WebKit/Source/WebKit/NetworkProcess/curl/NetworkDataTaskCurl.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
/*
 * Copyright (C) 2018 Sony Interactive Entertainment Inc.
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

// Derived from WebKit/WebKit/Source/WebCore/platform/network/curl/AuthenticationChallengeCurl.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
/*
 * Copyright (C) 2018 Sony Interactive Entertainment Inc.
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

#include "prx/libSceNKWebKit/src/SignIn.hpp"

#include "prx/libSceNKWebKit/include/CredentialStorageExports.hpp"
#include "prx/libSceNKWebKit/include/UrlParserExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/include/WtfValueExports.hpp"
#include "prx/libSceNKWebKit/src/NetworkLayout.hpp"
#include "prx/libSceNKWebKit/src/NetworkProxy.hpp"
#include "prx/libSceNKWebKit/src/NetworkStorageSessionAbi.hpp"

#include <cstddef>
#include <new>
#include <string_view>
#include <type_traits>
#include <utility>

namespace NKWebKit {

namespace {

constexpr std::int64_t kBasic = 1, kDigest = 2, kNegotiate = 4, kNtlm = 8;

bool IsEmpty(const WtfAbi::String& text) {
    return !text.impl || text.impl->length == 0;
}

Login NamedIn(const WtfAbi::URL& address) {
    return {_ZNK3WTF3URL4userEv(&address), _ZNK3WTF3URL8passwordEv(&address)};
}

bool IsSameLogin(const Login& left, const Login& right) {
    return left.persistence == right.persistence && NetworkAbi::SameText(left.user, right.user) && NetworkAbi::SameText(left.password, right.password);
}

WtfAbi::String StringOf(const std::u16string& text) {
    return _ZN3WTF10StringImpl6createEPKDsj(text.data(), static_cast<unsigned>(text.size()));
}

const WtfAbi::String& NoPartition() {
    static const auto& partition = *new const WtfAbi::String(WtfAbi::EmptyStringImpl());
    return partition;
}

template <typename TOperation>
decltype(auto) WithStorageLayout(TOperation operation) {
    using namespace NetworkAbi;
    return WithNetworkLayout<LegacyCredentialStorage, CredentialStorageSdk400, CredentialStorage, CredentialStorage616>(operation);
}

template <typename TOperation>
decltype(auto) WithSpace(const SignInArea& area, TOperation operation) {
    return WithStorageLayout([&]<typename Storage>(std::type_identity<Storage>) {
        typename Storage::Space space;
        space.host = StringOf(DecodeUtf8(area.host.data(), area.host.size()).value_or(std::u16string()));
        space.port = area.port;
        space.serverType = static_cast<decltype(space.serverType)>(area.serverType);
        space.realm = area.realm ? StringOf(*area.realm) : WtfAbi::String();
        space.authenticationScheme = static_cast<decltype(space.authenticationScheme)>(area.scheme);
        return operation(static_cast<const void*>(&space));
    });
}

template <typename TGet>
Login ReadLogin(TGet get) {
    return WithStorageLayout([&]<typename Storage>(std::type_identity<Storage>) -> Login {
        using Stored = typename Storage::Credential;
        alignas(Stored) std::byte place[sizeof(Stored)];
        get(static_cast<void*>(place));
        const std::unique_ptr<Stored, decltype([](Stored* read) { std::destroy_at(read); })> read(std::launder(reinterpret_cast<Stored*>(place)));
        if constexpr (std::is_same_v<Stored, Login>) return *read;
        else return read->base;
    });
}

template <typename TSet>
void WithStoredLogin(const Login& login, TSet set) {
    WithStorageLayout([&]<typename Storage>(std::type_identity<Storage>) {
        const typename Storage::Credential stored{login};
        set(static_cast<const void*>(&stored));
    });
}

ProtectionSpaceServerType ServerTypeOf(const RequestURL& address, bool isProxy) {
    if (address.scheme == "https") return isProxy ? ProtectionSpaceServerType::ProxyHTTPS : ProtectionSpaceServerType::HTTPS;
    return isProxy ? ProtectionSpaceServerType::ProxyHTTP : ProtectionSpaceServerType::HTTP;
}

ProtectionSpaceAuthenticationScheme StrongestScheme(std::int64_t methods) {
    if (methods & kNtlm) return ProtectionSpaceAuthenticationScheme::NTLM;
    if (methods & kNegotiate) return ProtectionSpaceAuthenticationScheme::Negotiate;
    if (methods & kDigest) return ProtectionSpaceAuthenticationScheme::HTTPDigest;
    if (methods & kBasic) return ProtectionSpaceAuthenticationScheme::HTTPBasic;
    return ProtectionSpaceAuthenticationScheme::Unknown;
}

std::optional<std::u16string> RealmOf(std::string_view header) {
    constexpr std::string_view parameter = "realm=";
    for (std::size_t position = 0; position + parameter.size() <= header.size(); ++position) {
        if (!EqualsIgnoringAsciiCase(header.substr(position, parameter.size()), parameter)) continue;
        auto realm = header.substr(position + parameter.size());
        realm = realm.substr(0, realm.find(','));
        if (realm.size() > 1 && realm.starts_with('"') && realm.ends_with('"')) realm = realm.substr(1, realm.size() - 2);
        return Latin1Text(realm);
    }
    return std::nullopt;
}

SignInArea AreaOf(const RequestURL& address, bool isProxy, std::int64_t methods, const std::string& header) {
    return {address.host, PortOf(address).value_or(0), ServerTypeOf(address, isProxy), RealmOf(header), StrongestScheme(methods)};
}

}  // namespace

bool HasLogin(const Login& login) {
    return !IsEmpty(login.user) || !IsEmpty(login.password);
}

SignInArea SignInArea::OfServer(const RequestURL& address, const HttpResponse& response) {
    return AreaOf(address, false, response.serverAuthentication, response.JoinedHeader("www-authenticate"));
}

SignInArea SignInArea::OfProxy(const RequestURL& proxy, const HttpResponse& response) {
    return AreaOf(proxy, true, response.proxyAuthentication, response.JoinedHeader("proxy-authenticate"));
}

std::int64_t SignInArea::Methods() const {
    switch (scheme) {
        case ProtectionSpaceAuthenticationScheme::HTTPBasic: return kBasic;
        case ProtectionSpaceAuthenticationScheme::HTTPDigest: return kDigest;
        case ProtectionSpaceAuthenticationScheme::NTLM: return kNtlm;
        case ProtectionSpaceAuthenticationScheme::Negotiate: return kNegotiate;
        default: return kAnyAuthentication;
    }
}

Retained<ProtectionSpace> SignInArea::ToObject() const {
    return Make<ProtectionSpace>(String::FromUtf8(host.c_str()), port, serverType, realm ? Make<String>(*realm) : nullptr, scheme);
}

Login SessionLogins::Get(const WtfAbi::URL& address) const {
    if (!storage) return {};
    return ReadLogin([&](void* result) { _ZN7WebCore17CredentialStorage3getERKN3WTF6StringERKNS1_3URLE(result, storage.get(), &NoPartition(), &address); });
}

Login SessionLogins::Get(const SignInArea& area) const {
    if (!storage) return {};
    return WithSpace(area, [&](const void* space) {
        return ReadLogin([&](void* result) { _ZN7WebCore17CredentialStorage3getERKN3WTF6StringERKNS_15ProtectionSpaceE(result, storage.get(), &NoPartition(), space); });
    });
}

void SessionLogins::Set(const Login& login, const WtfAbi::URL& address) {
    if (!storage) return;
    WithStoredLogin(login, [&](const void* stored) { _ZN7WebCore17CredentialStorage3setERKN3WTF6StringERKNS_10CredentialERKNS1_3URLE(storage.get(), &NoPartition(), stored, &address); });
}

void SessionLogins::Set(const Login& login, const SignInArea& area, const WtfAbi::URL& address) {
    if (!storage) storage = WithStorageLayout([]<typename Storage>(std::type_identity<Storage>) -> std::shared_ptr<void> { return std::make_shared<Storage>(); });
    WithSpace(area, [&](const void* space) {
        WithStoredLogin(login, [&](const void* stored) {
            _ZN7WebCore17CredentialStorage3setERKN3WTF6StringERKNS_10CredentialERKNS_15ProtectionSpaceERKNS1_3URLE(storage.get(), &NoPartition(), stored, space, &address);
        });
    });
}

void SessionLogins::Remove(const SignInArea& area) {
    if (!storage) return;
    WithSpace(area, [&](const void* space) { _ZN7WebCore17CredentialStorage6removeERKN3WTF6StringERKNS_15ProtectionSpaceE(storage.get(), &NoPartition(), space); });
}

void SessionLogins::Clear() {
    if (storage) _ZN7WebCore17CredentialStorage16clearCredentialsEv(storage.get());
}

void LoadSignIn::Start(SessionLogins& logins, const WebCoreAbi::OwnedUrl& address) {
    named = NamedIn(address);
    const auto plain = WithoutSignIn(address);
    if (HasLogin(named)) logins.Set(named, plain);
    else useAtOnce(logins.Get(plain));
}

void LoadSignIn::Redirect(const SessionLogins& logins, const WebCoreAbi::OwnedUrl& address, bool isSameOrigin) {
    named = NamedIn(address);
    sent = {};
    if (isSameOrigin && !HasLogin(named)) useAtOnce(logins.Get(WithoutSignIn(address)));
}

bool LoadSignIn::AnswerFromKnownLogins(SessionLogins& logins, const SignInArea& area, const WtfAbi::URL& address) {
    const bool isFirst = failures++ == 0;
    if (named.user.impl && named.password.impl) {
        Use(std::exchange(named, {WtfAbi::String(), WtfAbi::String()}), area);
        return true;
    }
    if (HasLogin(initial) || !isFirst) logins.Remove(area);
    if (!isFirst) return false;
    const auto known = logins.Get(area);
    if (!HasLogin(known) || IsSameLogin(known, initial)) return false;
    logins.Set(known, area, address);
    Use(known, area);
    return true;
}

void LoadSignIn::Use(const Login& login, const SignInArea& area) {
    sent = {Text(WtfAbi::ViewOf(login.user.impl)), Text(WtfAbi::ViewOf(login.password.impl)), area.Methods()};
}

void LoadSignIn::useAtOnce(const Login& login) {
    if (!HasLogin(login)) return;
    initial = login;
    sent = {Text(WtfAbi::ViewOf(login.user.impl)), Text(WtfAbi::ViewOf(login.password.impl)), kBasic};
}

}  // namespace NKWebKit
