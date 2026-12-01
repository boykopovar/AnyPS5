// Derived from https://github.com/WebKit/WebKit/blob/c55364d53f971f63a709976f168d932d558b8909/Source/WebCore/platform/network/curl/AuthenticationChallengeCurl.cpp
// Derived from https://github.com/WebKit/WebKit/blob/c55364d53f971f63a709976f168d932d558b8909/Source/WTF/wtf/URL.cpp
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
/*
 * Copyright (C) 2004-2020 Apple Inc. All rights reserved.
 * Copyright (C) 2012 Research In Motion Limited. All rights reserved.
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

#include "prx/libSceNKWebKit/include/CurlAuthenticationChallengeExports.hpp"

#include <cstdint>
#include <stdexcept>

namespace {

using namespace NKWebKit::WebCoreAbi;
using NKWebKit::WtfAbi::URL;

constexpr std::int64_t CurlAuthBasic = std::int64_t{1} << 0;
constexpr std::int64_t CurlAuthDigest = std::int64_t{1} << 1;
constexpr std::int64_t CurlAuthNegotiate = std::int64_t{1} << 2;
constexpr std::int64_t CurlAuthNtlm = std::int64_t{1} << 3;

char16_t CharacterAt(const NKWebKit::WtfAbi::StringView& view, unsigned index) {
    if (index >= view.length) return 0;
    return NKWebKit::WtfAbi::CodeUnitAt(view, index);
}

bool ProtocolIs(const URL& url, const char* protocol) {
    if (!(url.bits & 1)) return false;
    const unsigned schemeEnd = url.bits >> 6;
    const auto view = NKWebKit::WtfAbi::ViewOf(url.impl);
    for (unsigned i = 0; i < schemeEnd; ++i) {
        if (!protocol[i] || static_cast<char16_t>(CharacterAt(view, i) | 0x20) != static_cast<unsigned char>(protocol[i])) return false;
    }
    return !protocol[schemeEnd];
}

}

extern "C" {

CurlProtectionSpaceServerType APS5_VABI _ZN7WebCore23AuthenticationChallenge32protectionSpaceServerTypeFromURIERKN3WTF3URLEb(CurlAuthenticationChallenge*, const URL* url, bool isForProxy) {
    if (!url) throw std::invalid_argument("null WTF::URL");
    if (ProtocolIs(*url, "https")) return isForProxy ? CurlProtectionSpaceProxyHTTPS : CurlProtectionSpaceServerHTTPS;
    if (ProtocolIs(*url, "http")) return isForProxy ? CurlProtectionSpaceProxyHTTP : CurlProtectionSpaceServerHTTP;
    if (ProtocolIs(*url, "ftp")) return isForProxy ? CurlProtectionSpaceProxyFTP : CurlProtectionSpaceServerFTP;
    return isForProxy ? CurlProtectionSpaceProxyHTTP : CurlProtectionSpaceServerHTTP;
}

CurlProtectionSpaceAuthenticationScheme APS5_VABI _ZN7WebCore23AuthenticationChallenge32authenticationSchemeFromCurlAuthEl(CurlAuthenticationChallenge*, std::int64_t curlAuth) {
    if (curlAuth & CurlAuthNtlm) return CurlProtectionSpaceAuthenticationSchemeNTLM;
    if (curlAuth & CurlAuthNegotiate) return CurlProtectionSpaceAuthenticationSchemeNegotiate;
    if (curlAuth & CurlAuthDigest) return CurlProtectionSpaceAuthenticationSchemeHTTPDigest;
    if (curlAuth & CurlAuthBasic) return CurlProtectionSpaceAuthenticationSchemeHTTPBasic;
    return CurlProtectionSpaceAuthenticationSchemeUnknown;
}

}
