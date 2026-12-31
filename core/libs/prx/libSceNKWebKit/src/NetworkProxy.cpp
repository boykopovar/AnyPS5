// Derived from WebKit/WebKit/Source/WebCore/platform/network/curl/CurlProxySettings.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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

#include "prx/libSceNKWebKit/src/NetworkProxy.hpp"

#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/include/WtfValueExports.hpp"

#include <string_view>
#include <utility>

namespace NKWebKit {

namespace {

constexpr std::pair<std::string_view, std::uint16_t> kDefaultPorts[] = {{"http", 80}, {"https", 443}, {"socks4", 1080}, {"socks4a", 1080}, {"socks5", 1080}, {"socks5h", 1080}};
constexpr std::int64_t kBasic = 1, kDigest = 2, kNegotiate = 4, kNtlm = 8;

bool IsLetterOrDigit(char character) {
    return (character >= 'A' && character <= 'Z') || (character >= 'a' && character <= 'z') || (character >= '0' && character <= '9');
}

std::string Escaped(const std::string& text, std::string_view unescaped) {
    constexpr std::string_view digits = "0123456789ABCDEF";
    std::string part;
    for (const char character : text) {
        const auto byte = static_cast<unsigned char>(character);
        if (IsLetterOrDigit(character) || unescaped.find(character) != std::string_view::npos) part += character;
        else part.append({'%', digits[byte >> 4], digits[byte & 15]});
    }
    return part;
}

std::string SignInPart(const WtfAbi::String& text) {
    return text.impl ? Escaped(Text(WtfAbi::ViewOf(text.impl)), "-._~:%\t\n\r") : std::string();
}

std::string AddressWithPort(const RequestURL& url, std::uint16_t port) {
    const auto user = SignInPart(_ZNK3WTF3URL4userEv(&url.url));
    const auto password = SignInPart(_ZNK3WTF3URL8passwordEv(&url.url));
    const auto signIn = user.empty() && password.empty() ? std::string() : user + ":" + password + "@";
    return url.scheme + "://" + signIn + url.host + ":" + std::to_string(port);
}

}  // namespace

std::optional<std::uint16_t> PortOf(const RequestURL& url) {
    for (const auto& [scheme, port] : kDefaultPorts) {
        if (url.scheme == scheme) return url.port.value_or(port);
    }
    return std::nullopt;
}

NetworkProxy CustomNetworkProxy(const std::string& address, std::string ignoredHosts) {
    auto url = ParseURL(address);
    if (url.scheme.empty()) url = ParseURL("http:" + url.text);
    const auto port = PortOf(url);
    if (!port || url.host.empty()) return {{}, std::move(ignoredHosts)};
    return {AddressWithPort(ParseURL(AddressWithPort(url, *port)), *port), std::move(ignoredHosts)};
}

void SignInToProxy(NetworkProxy& proxy, const std::string& user, const std::string& password) {
    proxy.authentication = kAnyAuthentication;
    const auto url = ParseURL(proxy.address);
    const auto port = PortOf(url);
    if (!port) return;
    constexpr std::string_view unescaped = "-._~%";
    proxy.address = AddressWithPort(ParseURL(url.scheme + "://" + Escaped(user, unescaped) + ":" + Escaped(password, unescaped) + "@" + url.host + ":" + std::to_string(*port)), *port);
}

std::int64_t StrongestProxyAuthentication(std::int64_t available) {
    for (const auto method : {kNegotiate, kDigest, kNtlm, kBasic}) {
        if (available & method) return method;
    }
    return 0;
}

}  // namespace NKWebKit
