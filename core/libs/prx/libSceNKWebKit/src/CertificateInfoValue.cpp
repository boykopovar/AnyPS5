/* Derived from Source/WebCore/platform/network/curl/CertificateInfoCurl.cpp in WebKit-300.zip, WebKit-400.zip and WebKit-800.zip of https://www.playstation.com/en-us/oss/ps5/webkit/ */
/*
 * Copyright (C) 2019 Sony Interactive Entertainment Inc.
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

#include "prx/libSceNKWebKit/include/NetworkValueExports.hpp"

#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libSceNKWebKit/include/WtfValueExports.hpp"
#include "prx/libSceNKWebKit/src/NetworkLayout.hpp"

#include <cstring>
#include <memory>
#include <stdexcept>
#include <type_traits>

namespace {

using NKWebKit::NetworkAbi::CertificateInfo;
using NKWebKit::NetworkAbi::CertificateInfoSdk400;
using NKWebKit::NetworkAbi::LegacyCertificateInfo;
using NKWebKit::NetworkAbi::Vector;
using NKWebKit::WtfAbi::String;

constexpr int UnmatchedCommonName = 100;

template<typename Info>
Info& Checked(Info* info) {
    if (!info) throw std::invalid_argument("null WebCore::CertificateInfo");
    return *info;
}

template<bool KeepsCapacity>
void CopyWithoutSpareCapacity(Vector<std::uint8_t, KeepsCapacity>& target, const Vector<std::uint8_t, KeepsCapacity>& source) {
    source.Check();
    target.Append(source, 0, source.size);
}

template<typename Certificate, bool KeepsCapacity>
void CopyWithoutSpareCapacity(Vector<Certificate, KeepsCapacity>& target, const Vector<Certificate, KeepsCapacity>& source) {
    source.Check();
    target.Allocate(source.size);
    for (unsigned index = 0; index < source.size; ++index) {
        auto& certificate = *std::construct_at(target.buffer + index);
        ++target.size;
        CopyWithoutSpareCapacity(certificate, source.buffer[index]);
    }
}

String VerificationErrorDescription(int verificationError) {
    const char* description = verificationError == UnmatchedCommonName ? "unmatched common name" : X509_verify_cert_error_string_nid_postfix(verificationError);
    return _ZN3WTF10StringImpl6createEPKhj(reinterpret_cast<const unsigned char*>(description), static_cast<unsigned>(std::strlen(description)));
}

bool IsEmpty(const String& string) {
    return !string.impl || !string.impl->length;
}

template<typename Info>
bool HasPrivateKey(const Info& info) {
    return info.privateKey.size || !IsEmpty(info.privateKeyPassword);
}

template<typename Info>
void CopyPrivateKey(Info& copy, const Info& source) {
    CopyWithoutSpareCapacity(copy.privateKey, source.privateKey);
    copy.privateKeyPassword = _ZNKR3WTF6String12isolatedCopyEv(&source.privateKeyPassword);
}

template<typename Info>
void CopyVerificationError(Info& copy, const Info& source) {
    copy.verificationError = source.verificationError;
    if constexpr (requires { copy.verificationErrorDescription; }) copy.verificationErrorDescription = VerificationErrorDescription(source.verificationError);
}

template<typename Info>
void IsolatedCopy(Info* result, const Info* self) {
    const auto& source = Checked(self);
    auto& copy = *std::construct_at(&Checked(result));
    CopyWithoutSpareCapacity(copy.certificateChain, source.certificateChain);
    if constexpr (requires { copy.privateKey; }) {
        if (HasPrivateKey(source)) return CopyPrivateKey(copy, source);
    }
    CopyVerificationError(copy, source);
}

void IsolatedCopy616(CertificateInfo* result, const CertificateInfo* self) {
    const auto& source = Checked(self);
    auto& copy = *std::construct_at(&Checked(result));
    CopyWithoutSpareCapacity(copy.certificateChain, source.certificateChain);
    copy.verificationError = source.verificationError;
    if (source.privateKey.size) CopyPrivateKey(copy, source);
}

}  // namespace

extern "C" {

void* APS5_VABI _ZNK7WebCore15CertificateInfo12isolatedCopyEv(void* result, const void* self) {
    if (NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V616) {
        IsolatedCopy616(static_cast<CertificateInfo*>(result), static_cast<const CertificateInfo*>(self));
        return result;
    }
    NKWebKit::NetworkAbi::WithNetworkLayout<LegacyCertificateInfo, CertificateInfoSdk400, CertificateInfo, CertificateInfo>([=]<typename Info>(std::type_identity<Info>) {
        IsolatedCopy(static_cast<Info*>(result), static_cast<const Info*>(self));
    });
    return result;
}

}
