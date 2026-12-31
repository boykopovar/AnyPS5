/* Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/network/ResourceErrorBase.cpp */
/* Derived from Source/WebCore/platform/network/curl/ResourceErrorCurl.cpp in WebKit-400.zip and WebKit-800.zip of https://www.playstation.com/en-us/oss/ps5/webkit/ */
/* Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/network/curl/SynchronousLoaderClientCurl.cpp */
/*
 * Copyright (C) 2006 Apple Inc.  All rights reserved.
 * Copyright (C) 2009 Google Inc. All rights reserved.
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
 * Copyright (C) 2017 Sony Interactive Entertainment Inc.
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
/*
 * Copyright (C) 2017 Sony Interactive Entertainment Inc.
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

#include "prx/libSceNKWebKit/include/NetworkValueExports.hpp"

#include "prx/libSceNKWebKit/include/WtfValueExports.hpp"
#include "prx/libSceNKWebKit/src/ResourceErrorLayout.hpp"

#include <stdexcept>
#include <string_view>
#include <type_traits>
#include <utility>

namespace {

using NKWebKit::NetworkAbi::ConstructProgramError;
using NKWebKit::NetworkAbi::ResourceError;
using NKWebKit::NetworkAbi::ResourceError616;
using NKWebKit::WebCoreAbi::ResourceErrorType;
using NKWebKit::WtfAbi::String;

template<typename Error>
Error& Checked(Error* error) {
    if (!error) throw std::invalid_argument("null WebCore::ResourceError");
    return *error;
}

String Text(std::string_view text) {
    return _ZN3WTF10StringImpl6createEPKhj(reinterpret_cast<const unsigned char*>(text.data()), static_cast<unsigned>(text.size()));
}

template<typename Error>
void CopyIsolated(Error& copy, const Error& source) {
    copy.domain = _ZNKR3WTF6String12isolatedCopyEv(&source.domain);
    copy.errorCode = source.errorCode;
    String failingURL = _ZNKR3WTF6String12isolatedCopyEv(reinterpret_cast<const String*>(&source.failingURL));
    copy.failingURL.value = source.failingURL.value;
    copy.failingURL.value.impl = std::exchange(failingURL.impl, nullptr);
    copy.localizedDescription = _ZNKR3WTF6String12isolatedCopyEv(&source.localizedDescription);
    copy.type = source.type;
    if constexpr (requires { source.sslErrors; }) copy.sslErrors = source.sslErrors;
    if constexpr (requires { source.isLegacyTLSError; }) {
        copy.isClientCertificateRequired = source.isClientCertificateRequired;
        copy.isLegacyTLSError = source.isLegacyTLSError;
    }
    copy.tlsVerificationError = source.tlsVerificationError;
    copy.tlsVerificationErrorDescription = _ZNKR3WTF6String12isolatedCopyEv(&source.tlsVerificationErrorDescription);
}

template<typename Error>
void SetBadResponse(Error& error) {
    if constexpr (std::is_same_v<Error, ResourceError616>) return;
    error.domain = Text("CURL");
    error.localizedDescription = Text("Bad Server Response");
    error.type = ResourceErrorType::General;
}

}  // namespace

extern "C" {

void* APS5_VABI _ZNK7WebCore17ResourceErrorBase12isolatedCopyEv(void* result, const void* self) {
    return ConstructProgramError(result, [=]<typename Error>(Error& copy) { CopyIsolated(copy, Checked(static_cast<const Error*>(self))); });
}

void APS5_VABI _ZN7WebCore17ResourceErrorBase7setTypeENS0_4TypeE(ResourceError* self, ResourceErrorType type) {
    Checked(self).type = type;
}

void* APS5_VABI _ZN7WebCore23SynchronousLoaderClient24platformBadResponseErrorEv(void* result) {
    return ConstructProgramError(result, [](auto& error) { SetBadResponse(error); });
}

}
