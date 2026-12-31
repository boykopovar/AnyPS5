// Derived from WebKit/WebKit/Source/WebKit/NetworkProcess/curl/NetworkSessionCurl.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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

// Derived from WebKit/WebKit/Source/WebKit/NetworkProcess/Cookies/WebCookieManager.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
/*
 * Copyright (C) 2011, 2013 Apple Inc. All rights reserved.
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

// Derived from WebKit/WebKit/Source/WebKit/UIProcess/Network/NetworkProcessProxy.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
/*
 * Copyright (C) 2012-2020 Apple Inc. All rights reserved.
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

#include "prx/libSceNKWebKit/src/NetworkProcess.hpp"

#include "prx/libSceNKWebKit/src/HttpCookies.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/RequestAddress.hpp"
#include "prx/libSceNKWebKit/src/RunLoop.hpp"

#include <utility>

namespace NKWebKit {

namespace {

using WebCoreAbi::SessionCookieJar;

std::shared_ptr<SessionCookieJar> CookieFile(const std::u16string& path) {
    static auto& files = *new std::map<std::u16string, std::shared_ptr<SessionCookieJar>>;
    auto& file = files[path.empty() ? u"cookie.jar.db" : path];
    if (!file) file = std::make_shared<SessionCookieJar>();
    return file;
}

std::shared_ptr<NetworkProcess> NewNetworkProcess() {
    return {new NetworkProcess, [](const NetworkProcess* process) { EnsureOnMainRunLoop([process] { delete process; }); }};
}

}  // namespace

std::unique_lock<std::recursive_mutex> LockNetworkState() {
    static auto& mutex = *new std::recursive_mutex;
    return std::unique_lock(mutex);
}

NetworkSession::NetworkSession(const NetworkSessionSettings& settings)
    : cookies(settings.isPersistent ? CookieFile(settings.cookieFile) : std::make_shared<SessionCookieJar>()) {}

SessionCookieJar& NetworkSession::Cookies() {
    if (!std::exchange(isOpen, true)) cookies->deleteSessionCookies();
    return *cookies;
}

void NetworkSession::DeleteAllCookies() {
    auto& jar = Cookies();
    if (acceptPolicy != CookieAcceptPolicy::Never) jar.deleteAllCookies();
}

NetworkSession* NetworkProcess::Session(std::uint64_t identifier) {
    const auto session = sessions.find(identifier);
    return session == sessions.end() ? nullptr : &session->second;
}

void NetworkProcess::AddSession(const NetworkSessionSettings& settings) {
    if (!sessions.try_emplace(settings.identifier, settings).second) return;
    proxy = settings.proxy;
    addRootCertificates(settings.additionalRootCertificates);
}

void NetworkProcess::SetAcceptPolicy(std::uint64_t identifier, CookieAcceptPolicy policy) {
    const bool isForOneSession = ProgramWebKitVersion() == WebKitVersion::V616;
    for (auto& [owner, session] : sessions) {
        if (!isForOneSession || owner == identifier) session.acceptPolicy = policy;
    }
}

void NetworkProcess::SetProxy(std::uint64_t identifier, const NetworkProxy& custom) {
    if (Session(identifier)) proxy = custom;
}

void NetworkProcess::SetAdditionalRootCertificates(std::uint64_t identifier, const std::string& certificates) {
    if (Session(identifier)) addRootCertificates(certificates);
}

void NetworkProcess::DidReceiveResponse(std::uint64_t identifier, const std::string& address, const HttpResponse& response) {
    if (response.proxyAuthentication) proxy.authentication = StrongestProxyAuthentication(response.proxyAuthentication);
    auto* const session = Session(identifier);
    if (session && session->acceptPolicy != CookieAcceptPolicy::Never) StoreCookies(session->Cookies(), ParseURL(address).url, response);
}

void NetworkProcess::SignInToProxy(const Login& login) {
    NKWebKit::SignInToProxy(proxy, Text(WtfAbi::ViewOf(login.user.impl)), Text(WtfAbi::ViewOf(login.password.impl)));
}

void NetworkProcess::ClearLogins() {
    for (auto& [identifier, session] : sessions) session.Logins().Clear();
}

void NetworkProcess::addRootCertificates(const std::string& certificates) {
    if (certificates.find("-----BEGIN CERTIFICATE-----") != std::string::npos) additionalRootCertificates = certificates;
}

NetworkProcessProxy& NetworkProcessProxy::Default() {
    static auto& proxy = *new NetworkProcessProxy;
    return proxy;
}

NetworkProcessProxy::NetworkProcessProxy() : process(NewNetworkProcess()) {}

std::shared_ptr<NetworkProcess> NetworkProcessProxy::Process() const {
    const auto lock = LockNetworkState();
    return process;
}

bool NetworkProcessProxy::HasSession(std::uint64_t identifier) const {
    const auto lock = LockNetworkState();
    return sessions.contains(identifier);
}

void NetworkProcessProxy::AddSession(const NetworkSessionSettings& settings) {
    const auto lock = LockNetworkState();
    if (sessions.insert(settings.identifier).second) Send([settings](NetworkProcess& receiver) { receiver.AddSession(settings); });
}

void NetworkProcessProxy::RemoveSession(std::uint64_t identifier) {
    const auto lock = LockNetworkState();
    if (sessions.erase(identifier) == 0) return;
    Send([identifier](NetworkProcess& receiver) { receiver.RemoveSession(identifier); });
    if (sessions.empty()) process = NewNetworkProcess();
}

void NetworkProcessProxy::Send(Message message) const {
    const auto lock = LockNetworkState();
    auto deliver = [receiver = process, message = std::move(message)] { message(*receiver); };
    if (ProgramWebKitVersion() == WebKitVersion::V610) return DispatchOnMainRunLoop(std::move(deliver));
    EnsureOnMainRunLoop([deliver = std::move(deliver)] { DispatchOnMainRunLoop(deliver); });
}

}  // namespace NKWebKit
