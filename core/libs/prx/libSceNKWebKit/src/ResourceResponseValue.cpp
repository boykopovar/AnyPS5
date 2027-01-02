/* Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/network/ResourceResponseBase.cpp */
/* Derived from Source/WebCore/platform/network/curl/ResourceResponse.h in WebKit-300.zip of https://www.playstation.com/en-us/oss/ps5/webkit/ */
/*
 * Copyright (C) 2006, 2008, 2016 Apple Inc. All rights reserved.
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
 * Copyright (C) 2006 Apple Inc.  All rights reserved.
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

#include "prx/libSceNKWebKit/include/NetworkValueExports.hpp"

#include "prx/libSceNKWebKit/include/ResourceResponseExports.hpp"
#include "prx/libSceNKWebKit/src/NetworkLayout.hpp"
#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <type_traits>

namespace {

using NKWebKit::HttpAbi::HTTPHeaderName;
using NKWebKit::NetworkAbi::LegacyResourceResponse;
using NKWebKit::NetworkAbi::ResourceResponse;
using NKWebKit::NetworkAbi::ResourceResponse616;
using NKWebKit::NetworkAbi::ResourceResponseSdk400;
using NKWebKit::NetworkAbi::ResponseHead;
using NKWebKit::WtfAbi::AtomFrom;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::URL;

template<typename T>
T& Checked(T* object, const char* message = "null WebCore::ResourceResponse") {
    if (!object) throw std::invalid_argument(message);
    return *object;
}

const URL& CheckedURL(const URL* url) {
    return Checked(url, "null WTF::URL");
}

const String& CheckedString(const String* string) {
    return Checked(string, "null WTF::String");
}

ResponseHead& Head(void* self) {
    return Checked(static_cast<ResponseHead*>(self));
}

template<typename Operation>
decltype(auto) WithProgramResponse(Operation operation) {
    return NKWebKit::NetworkAbi::WithNetworkLayout<LegacyResourceResponse, ResourceResponseSdk400, ResourceResponse, ResourceResponse616>(operation);
}

template<typename Operation>
auto ReadTail(const void* self, Operation operation) {
    return WithProgramResponse([&]<typename Response>(std::type_identity<Response>) { return operation(Checked(static_cast<const Response*>(self)).tail); });
}

template<typename Operation>
void ChangeTail(void* self, Operation operation) {
    WithProgramResponse([&]<typename Response>(std::type_identity<Response>) {
        auto& tail = Checked(static_cast<Response*>(self)).tail;
        operation(tail);
        tail.MarkNotNull();
    });
}

void MarkNotNull(void* self) {
    ChangeTail(self, [](auto&) {});
}

int StatusCode(const void* self) {
    return ReadTail(self, [](const auto& tail) -> int { return tail.httpStatusCode; });
}

template<typename Response>
Response& Construct(void* self) {
    return *std::construct_at(&Checked(static_cast<Response*>(self)));
}

template<typename Response>
void Construct(void* self, const URL* url, const String* mimeType, long long expectedLength, const String* textEncodingName) {
    CheckedURL(url);
    const auto mimeTypeAtom = AtomFrom(CheckedString(mimeType));
    const auto textEncodingNameAtom = AtomFrom(CheckedString(textEncodingName));
    auto& response = Construct<Response>(self);
    response.head.url = NKWebKit::NetworkAbi::URL(*url);
    response.head.mimeType = mimeTypeAtom;
    response.head.expectedContentLength = expectedLength;
    response.head.textEncodingName = textEncodingNameAtom;
    response.certificateInfo.EmplaceEmpty();
    response.tail.MarkNotNull();
}

void ConstructForProgram(void* self) {
    WithProgramResponse([=]<typename Response>(std::type_identity<Response>) { Construct<Response>(self); });
}

void ConstructForProgram(void* self, const URL* url, const String* mimeType, long long expectedLength, const String* textEncodingName) {
    WithProgramResponse([=]<typename Response>(std::type_identity<Response>) { Construct<Response>(self, url, mimeType, expectedLength, textEncodingName); });
}

void Copy(void* self, const void* other) {
    WithProgramResponse([=]<typename Response>(std::type_identity<Response>) { std::construct_at(&Checked(static_cast<Response*>(self)), Checked(static_cast<const Response*>(other))); });
}

void Destroy(void* self) {
    WithProgramResponse([=]<typename Response>(std::type_identity<Response>) { std::destroy_at(&Checked(static_cast<Response*>(self))); });
}

template<typename Response>
void ConstructRedirect(void* result, const URL* from, const URL* to) {
    CheckedURL(from);
    CheckedURL(to);
    auto& response = Construct<Response>(result);
    response.head.url = NKWebKit::NetworkAbi::URL(*from);
    response.head.httpVersion = AtomFrom("HTTP/1.1");
    response.tail.httpStatusCode = 302;
    response.tail.MarkNotNull();
    auto& headers = *static_cast<NKWebKit::HttpAbi::HTTPHeaderMap*>(static_cast<void*>(&response.head.httpHeaderFields));
    const NKWebKit::NetworkAbi::URL location(*to);
    UpdateCommonHeader_nid_no_patch(headers, HTTPHeaderName::Location, reinterpret_cast<const String&>(location), false);
    UpdateCommonHeader_nid_no_patch(headers, HTTPHeaderName::CacheControl, AtomFrom("no-store"), false);
}

}  // namespace

extern "C" {

void APS5_VABI _ZN7WebCore20ResourceResponseBaseC1Ev(void* self) {
    ConstructForProgram(self);
}

void APS5_VABI _ZN7WebCore20ResourceResponseBaseC2Ev(void* self) {
    ConstructForProgram(self);
}

void APS5_VABI _ZN7WebCore20ResourceResponseBaseC1ERKN3WTF3URLERKNS1_6StringExS7_(void* self, const URL* url, const String* mimeType, long long expectedLength, const String* textEncodingName) {
    ConstructForProgram(self, url, mimeType, expectedLength, textEncodingName);
}

void APS5_VABI _ZN7WebCore20ResourceResponseBaseC2ERKN3WTF3URLERKNS1_6StringExS7_(void* self, const URL* url, const String* mimeType, long long expectedLength, const String* textEncodingName) {
    ConstructForProgram(self, url, mimeType, expectedLength, textEncodingName);
}

void* APS5_VABI _ZN7WebCore20ResourceResponseBase25syntheticRedirectResponseERKN3WTF3URLES4_(void* result, const URL* from, const URL* to) {
    WithProgramResponse([=]<typename Response>(std::type_identity<Response>) { ConstructRedirect<Response>(result, from, to); });
    return result;
}

void APS5_VABI _ZN7WebCore20ResourceResponseBase6setURLERKN3WTF3URLE(void* self, const URL* url) {
    auto& head = Head(self);
    CheckedURL(url);
    MarkNotNull(self);
    head.url = NKWebKit::NetworkAbi::URL(*url);
}

void APS5_VABI _ZN7WebCore20ResourceResponseBase24setExpectedContentLengthEx(void* self, long long expectedContentLength) {
    Head(self).expectedContentLength = expectedContentLength;
    MarkNotNull(self);
}

void APS5_VABI _ZN7WebCore20ResourceResponseBase17setHTTPStatusCodeEi(void* self, int statusCode) {
    ChangeTail(self, [=](auto& tail) { tail.httpStatusCode = static_cast<std::int16_t>(statusCode); });
}

void APS5_VABI _ZN7WebCore20ResourceResponseBase7setTypeENS0_4TypeE(void* self, std::uint8_t type) {
    ChangeTail(self, [=](auto& tail) { tail.SetType(type); });
}

int APS5_VABI _ZNK7WebCore20ResourceResponseBase14httpStatusCodeEv(const void* self) {
    return StatusCode(self);
}

bool APS5_VABI _ZNK7WebCore20ResourceResponseBase12isSuccessfulEv(const void* self) {
    const int statusCode = StatusCode(self);
    return statusCode >= 200 && statusCode < 300;
}

bool APS5_VABI _ZNK7WebCore20ResourceResponseBase13isRedirectionEv(const void* self) {
    const int statusCode = StatusCode(self);
    return statusCode == 301 || statusCode == 302 || statusCode == 303 || statusCode == 307 || statusCode == 308;
}

std::uint8_t APS5_VABI _ZNK7WebCore20ResourceResponseBase6sourceEv(const void* self) {
    return ReadTail(self, [](const auto& tail) { return tail.Source(); });
}

void APS5_VABI _ZN7WebCore20ResourceResponseBase11setMimeTypeERKN3WTF6StringE(void* self, const String* mimeType) {
    Head(self).mimeType = AtomFrom(CheckedString(mimeType));
    MarkNotNull(self);
}

void APS5_VABI _ZN7WebCore20ResourceResponseBase19setTextEncodingNameERKN3WTF6StringE(void* self, const String* encodingName) {
    Head(self).textEncodingName = AtomFrom(CheckedString(encodingName));
    MarkNotNull(self);
}

void APS5_VABI _ZN7WebCore20ResourceResponseBase17setHTTPStatusTextERKN3WTF6StringE(void* self, const String* statusText) {
    Head(self).httpStatusText = AtomFrom(CheckedString(statusText));
}

void APS5_VABI _ZN7WebCore20ResourceResponseBase14setHTTPVersionERKN3WTF6StringE(void* self, const String* versionText) {
    Head(self).httpVersion = AtomFrom(CheckedString(versionText));
}

void APS5_VABI _ZNK7WebCore20ResourceResponseBase22includeCertificateInfoEv(const void* self) {
    WithProgramResponse([=]<typename Response>(std::type_identity<Response>) {
        auto& certificateInfo = const_cast<Response&>(Checked(static_cast<const Response*>(self))).certificateInfo;
        if (!certificateInfo.hasValue) certificateInfo.EmplaceEmpty();
    });
}

void APS5_VABI _ZN7WebCore16ResourceResponseC1Ev(void* self) {
    ConstructForProgram(self);
}

void APS5_VABI _ZN7WebCore16ResourceResponseC2Ev(void* self) {
    ConstructForProgram(self);
}

void APS5_VABI _ZN7WebCore16ResourceResponseC1ERKN3WTF3URLERKNS1_6StringExS7_(void* self, const URL* url, const String* mimeType, long long expectedLength, const String* textEncodingName) {
    ConstructForProgram(self, url, mimeType, expectedLength, textEncodingName);
}

void APS5_VABI _ZN7WebCore16ResourceResponseC2ERKN3WTF3URLERKNS1_6StringExS7_(void* self, const URL* url, const String* mimeType, long long expectedLength, const String* textEncodingName) {
    ConstructForProgram(self, url, mimeType, expectedLength, textEncodingName);
}

void APS5_VABI _ZN7WebCore16ResourceResponseC1ERKS0_(void* self, const void* other) {
    Copy(self, other);
}

void APS5_VABI _ZN7WebCore16ResourceResponseC2ERKS0_(void* self, const void* other) {
    Copy(self, other);
}

void* APS5_VABI _ZN7WebCore16ResourceResponseaSERKS0_(void* self, const void* other) {
    WithProgramResponse([=]<typename Response>(std::type_identity<Response>) { Checked(static_cast<Response*>(self)) = Checked(static_cast<const Response*>(other)); });
    return self;
}

void APS5_VABI _ZN7WebCore16ResourceResponseD1Ev(void* self) {
    Destroy(self);
}

void APS5_VABI _ZN7WebCore16ResourceResponseD2Ev(void* self) {
    Destroy(self);
}

void* APS5_VABI _ZNK7WebCore16ResourceResponse13cfURLResponseEv(const void* self) {
    Checked(static_cast<const ResponseHead*>(self));
    return nullptr;
}

String APS5_VABI _ZNK7WebCore16ResourceResponse25platformSuggestedFilenameEv(const void* self) {
    return _ZNK7WebCore20ResourceResponseBase17suggestedFilenameEv(static_cast<const NKWebKit::WebCoreAbi::ResourceResponseBase*>(self));
}

}
