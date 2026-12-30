// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/network/CacheValidation.cpp
/*
 * Copyright (C) 2014-2017 Apple Inc. All rights reserved.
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

#include "prx/libSceNKWebKit/include/CacheValidationExports.hpp"

#include "prx/libSceNKWebKit/include/CacheControlExports.hpp"
#include "prx/libSceNKWebKit/include/HttpHeaderMapExports.hpp"
#include "prx/libSceNKWebKit/include/NetworkValueExports.hpp"
#include "prx/libSceNKWebKit/include/ResourceResponseExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/ResponseTimes.hpp"
#include "prx/libSceNKWebKit/src/WtfLettersLiteral.hpp"

#include <algorithm>
#include <cmath>
#include <span>
#include <stdexcept>
#include <string_view>

namespace {

using NKWebKit::WebCoreAbi::ResourceResponseBase;
using NKWebKit::WtfAbi::StringView;
using CacheStatus = WebCore::RedirectChainCacheStatus;

template<typename T>
T& Checked(T* pointer) {
    if (!pointer) throw std::invalid_argument("null cache validation argument");
    return *pointer;
}

template<typename TEntry>
std::span<const TEntry> Entries(const NKWebKit::HttpAbi::HeaderVector<TEntry>& entries) {
    if (entries.size > entries.capacity) throw std::invalid_argument("invalid header vector size");
    if (entries.size && !entries.buffer) throw std::invalid_argument("null header vector storage");
    return {entries.buffer, entries.size};
}

StringView NameView(const NKWebKit::WtfAbi::String& name) {
    if (!name.impl) throw std::invalid_argument("null name in WebCore::HTTPHeaderMap");
    const StringView view = NKWebKit::WtfAbi::ViewOf(name.impl);
    if (view.length && !view.data) throw std::invalid_argument("null WTF character buffer");
    return view;
}

bool StartsWith(const StringView& header, std::string_view lowerCase) {
    if (header.length < lowerCase.size()) return false;
    for (unsigned index = 0; index < lowerCase.size(); ++index) {
        if (NKWebKit::WtfAbi::ToASCIILower(NKWebKit::WtfAbi::CodeUnitAt(header, index)) != static_cast<unsigned char>(lowerCase[index])) return false;
    }
    return true;
}

bool ShouldUpdateAfterRevalidation(const StringView& header) {
    static constexpr std::string_view ignoredNames[] = {
        "allow",
        "connection",
        "etag",
        "keep-alive",
        "last-modified",
        "proxy-authenticate",
        "proxy-connection",
        "trailer",
        "transfer-encoding",
        "upgrade",
        "www-authenticate",
        "x-frame-options",
        "x-xss-protection",
    };
    static constexpr std::string_view ignoredPrefixes[] = {"content-", "x-content-", "x-webkit-"};
    if (NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V616 && StartsWith(header, "content-security-")) return true;
    return std::ranges::none_of(ignoredNames, [&](std::string_view name) { return header.length == name.size() && StartsWith(header, name); })
        && std::ranges::none_of(ignoredPrefixes, [&](std::string_view prefix) { return StartsWith(header, prefix); });
}

bool IsInHTTPFamily(const ResourceResponseBase& response) {
    constexpr unsigned protocolIsInHTTPFamily = 2;
    return response.url.bits & protocolIsInHTTPFamily;
}

double FreshnessLifetime(const ResourceResponseBase& response, double maxAge, double responseTime) {
    constexpr int movedPermanently = 301;
    constexpr int gone = 410;
    constexpr double secondsPerYear = 365 * 24 * 60 * 60;
    constexpr double heuristicFraction = 0.1;
    if (!std::isnan(maxAge)) return maxAge;
    const double effectiveDate = NKWebKit::WebCoreAbi::ResponseDate(response).value_or(responseTime);
    if (const auto expires = NKWebKit::WebCoreAbi::ResponseExpires(response)) return *expires - effectiveDate;
    const int status = _ZNK7WebCore20ResourceResponseBase14httpStatusCodeEv(&response);
    if (status == movedPermanently || status == gone) return secondsPerYear;
    const auto lastModified = NKWebKit::WebCoreAbi::ResponseLastModified(response);
    return lastModified ? (effectiveDate - *lastModified) * heuristicFraction : 0;
}

}  // namespace

extern "C" {

WTF::Seconds APS5_VABI _ZN7WebCore37computeFreshnessLifetimeForHTTPFamilyERKNS_16ResourceResponseEN3WTF8WallTimeE(
    const ResourceResponseBase* response, WTF::WallTime responseTime) {
    if (!IsInHTTPFamily(Checked(response))) return {};
    const double maxAge = _ZN7WebCore27parseCacheControlDirectivesERKNS_13HTTPHeaderMapE(response->httpHeaderFields).maxAge;
    return {FreshnessLifetime(*response, maxAge, responseTime.m_value)};
}

void APS5_VABI _ZN7WebCore25updateRedirectChainStatusERNS_24RedirectChainCacheStatusERKNS_16ResourceResponseE(
    CacheStatus* chain, const ResourceResponseBase* response) {
    auto& redirects = Checked(chain);
    if (redirects.status == CacheStatus::Status::NotCachedRedirection) return;
    const auto directives = _ZN7WebCore27parseCacheControlDirectivesERKNS_13HTTPHeaderMapE(Checked(response).httpHeaderFields);
    if (directives.noStore || directives.noCache || directives.mustRevalidate) {
        redirects.status = CacheStatus::Status::NotCachedRedirection;
        return;
    }
    const auto now = _ZN3WTF8WallTime3nowEv();
    const double lifetime = IsInHTTPFamily(*response) ? FreshnessLifetime(*response, directives.maxAge, now.m_value) : 0;
    const auto age = _ZN7WebCore17computeCurrentAgeERKNS_16ResourceResponseEN3WTF8WallTimeE(*response, now);
    redirects.endOfValidity.m_value = std::min(redirects.endOfValidity.m_value, now.m_value + lifetime - age.m_value);
    redirects.status = CacheStatus::Status::CachedRedirection;
}

void APS5_VABI _ZN7WebCore38updateResponseHeadersAfterRevalidationERNS_16ResourceResponseERKS0_(
    ResourceResponseBase* response, const ResourceResponseBase* validatingResponse) {
    Checked(response);
    const auto& headers = Checked(validatingResponse).httpHeaderFields;
    const auto common = Entries(headers.common);
    const auto uncommon = Entries(headers.uncommon);
    for (const auto& entry : common) _ZN7WebCore20httpHeaderNameStringENS_14HTTPHeaderNameE(entry.key);
    for (const auto& entry : uncommon) NameView(entry.key);
    for (const auto& [name, value] : common) {
        if (ShouldUpdateAfterRevalidation(_ZN7WebCore20httpHeaderNameStringENS_14HTTPHeaderNameE(name)))
            _ZN7WebCore20ResourceResponseBase18setHTTPHeaderFieldENS_14HTTPHeaderNameERKN3WTF6StringE(response, name, value);
    }
    for (const auto& [name, value] : uncommon) {
        if (ShouldUpdateAfterRevalidation(NameView(name)))
            _ZN7WebCore20ResourceResponseBase18setHTTPHeaderFieldERKN3WTF6StringES4_(response, name, value);
    }
}

}
