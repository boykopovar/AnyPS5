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

#include "prx/libSceNKWebKit/include/ResourceResponseExports.hpp"
#include "prx/libSceNKWebKit/include/CacheControlExports.hpp"
#include "prx/libSceNKWebKit/include/HttpHeaderMapExports.hpp"
#include "prx/libSceNKWebKit/include/InventoryExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/ResponseTimes.hpp"
#include "prx/libSceNKWebKit/src/ReturnedSeconds.hpp"
#include "prx/libSceIcu/Properties.hpp"

#include <cmath>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>

namespace {

using NKWebKit::WebCoreAbi::ResourceResponseBase;

using NKWebKit::HttpAbi::HTTPHeaderName;
using NKWebKit::HttpAbi::ProgramHeaderName;
using NKWebKit::WebCoreAbi::ReturnedPair;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringImpl;

template<class Response>
Response& Checked(Response* self) {
    if (!self) throw std::invalid_argument("null WebCore::ResourceResponseBase");
    return *self;
}

bool IsEmpty(const String& value) {
    return !value.impl || !value.impl->length;
}

String Header(const ResourceResponseBase* self, ProgramHeaderName name) {
    if (!name.Name())
        throw std::out_of_range("invalid HTTPHeaderName");
    return _ZNK7WebCore13HTTPHeaderMap3getENS_14HTTPHeaderNameE(&Checked(self).httpHeaderFields, name);
}

NKWebKit::HttpAbi::CacheControlDirectives CacheControl(const ResourceResponseBase* self) {
    return _ZN7WebCore27parseCacheControlDirectivesERKNS_13HTTPHeaderMapE(Checked(self).httpHeaderFields);
}

std::optional<double> OptionalTime(double seconds) {
    return std::isnan(seconds) ? std::nullopt : std::optional(seconds);
}

ReturnedPair ReturnTime(void* first, const void* second, std::optional<double> (*read)(const ResourceResponseBase&)) {
    return NKWebKit::WebCoreAbi::ReturnSeconds(first, second, [&](const void* response) {
        return read(Checked(static_cast<const ResourceResponseBase*>(response)));
    });
}

std::optional<double> HeaderDate(const ResourceResponseBase& response, HTTPHeaderName name) {
    const auto value = Header(&response, name);
    if (IsEmpty(value)) return {};
    const auto utf8 = _ZNK3WTF6String4utf8ENS_14ConversionModeE(&value, 0);
    if (!utf8.buffer) return {};
    const auto milliseconds = _ZN3WTF37parseDateFromNullTerminatedCharactersEPKc(
        reinterpret_cast<const char*>(utf8.buffer + 1));
    if (!std::isfinite(milliseconds)) return {};
    return milliseconds / 1000;
}

template<class Operation>
auto VisitString(const StringImpl* impl, Operation operation) {
    if (!impl || !impl->length) return operation(std::string_view{});
    if (!impl->data) throw std::invalid_argument("null response string storage");
    if (impl->hashAndFlags & 4) return operation(std::string_view(static_cast<const char*>(impl->data), impl->length));
    return operation(std::u16string_view(static_cast<const char16_t*>(impl->data), impl->length));
}

bool HasWebKit616() {
    return NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V616;
}

bool IsSpace(char16_t value) {
    constexpr signed char whiteSpaceNeutral = 9;
    if (value > 0xff && !HasWebKit616()) return u_charDirection_nid_postfix(value) == whiteSpaceNeutral;
    return value == ' ' || (value >= '\t' && value <= '\r');
}

template<class Char>
std::basic_string_view<Char> Trim(std::basic_string_view<Char> value) {
    const auto isSpace = [](Char character) { return IsSpace(static_cast<std::make_unsigned_t<Char>>(character)); };
    while (!value.empty() && isSpace(value.front())) value.remove_prefix(1);
    while (!value.empty() && isSpace(value.back())) value.remove_suffix(1);
    return value;
}

template<class Char>
bool MatchesAscii(std::basic_string_view<Char> value, std::string_view expected, bool ignoreCase = false) {
    if (value.size() != expected.size()) return false;
    for (std::size_t index = 0; index < value.size(); ++index) {
        auto character = value[index];
        if (ignoreCase && character >= 'A' && character <= 'Z') character += 'a' - 'A';
        if (character != expected[index]) return false;
    }
    return true;
}

bool IsAttachment(const String& disposition) {
    return VisitString(disposition.impl, [](auto value) {
        return MatchesAscii(Trim(value.substr(0, value.find(';'))), "attachment", true);
    });
}

template<class Char>
String DecodeFilename(std::basic_string_view<Char> value) {
    if (value.size() > 0x7fffffff) throw std::length_error("response string too long");
    if (value.empty()) return String(NKWebKit::WtfAbi::EmptyStringImpl());
    if constexpr (sizeof(Char) == 1) {
        const auto* const characters = reinterpret_cast<const unsigned char*>(value.data());
        if (HasWebKit616()) return _ZN3WTF6String26fromUTF8WithLatin1FallbackEPKhm(characters, value.size());
        return _ZN3WTF10StringImpl6createEPKhj(characters, static_cast<unsigned>(value.size()));
    } else {
        return _ZN3WTF10StringImpl6createEPKDsj(value.data(), static_cast<unsigned>(value.size()));
    }
}

template<class Char>
std::optional<std::basic_string_view<Char>> FilenameParameter(std::basic_string_view<Char> remaining) {
    while (!remaining.empty()) {
        const auto semicolon = remaining.find(';');
        const auto field = remaining.substr(0, semicolon);
        const auto equal = field.find('=');
        if (equal != field.npos && MatchesAscii(Trim(field.substr(0, equal)), "filename")) {
            auto value = Trim(field.substr(equal + 1));
            const std::size_t shortestQuotedSize = HasWebKit616() ? 2 : 1;
            if (value.size() >= shortestQuotedSize && value.front() == '"') value = value.substr(1, value.size() - 2);
            return value;
        }
        if (semicolon == remaining.npos) break;
        remaining.remove_prefix(semicolon + 1);
    }
    return std::nullopt;
}

template<class Char>
String ParseFilename(std::basic_string_view<Char> disposition) {
    const auto filename = FilenameParameter(disposition);
    return filename ? DecodeFilename(*filename) : String();
}

String Filename(const String& disposition) {
    return VisitString(disposition.impl, [](auto value) { return ParseFilename(value); });
}

template<class Char>
String SanitizeFilename(std::basic_string_view<Char> value) {
    constexpr std::string_view prefix = "attachment; filename=\"";
    std::basic_string<Char> escaped(prefix.begin(), prefix.end());
    for (auto character : value) {
        if (character == '\\' || character == '"') escaped.push_back('\\');
        escaped.push_back(character);
    }
    escaped.push_back('"');
    if (escaped.size() > 0x7fffffff) throw std::length_error("content disposition too long");
    return ParseFilename(std::basic_string_view<Char>(escaped));
}

}

namespace NKWebKit::WebCoreAbi {

std::optional<double> ResponseMaxAge(const ResourceResponseBase& response) {
    return OptionalTime(CacheControl(&response).maxAge);
}

std::optional<double> ResponseStaleWhileRevalidate(const ResourceResponseBase& response) {
    return OptionalTime(CacheControl(&response).staleWhileRevalidate);
}

std::optional<double> ResponseDate(const ResourceResponseBase& response) {
    return HeaderDate(response, HTTPHeaderName::Date);
}

std::optional<double> ResponseExpires(const ResourceResponseBase& response) {
    return HeaderDate(response, HTTPHeaderName::Expires);
}

std::optional<double> ResponseLastModified(const ResourceResponseBase& response) {
    return HeaderDate(response, HTTPHeaderName::LastModified);
}

std::optional<double> ResponseAge(const ResourceResponseBase& response) {
    const auto age = Header(&response, HTTPHeaderName::Age);
    return VisitString(age.impl, [](auto value) -> std::optional<double> {
        if (value.empty()) return {};
        bool ok;
        double seconds;
        if constexpr (sizeof(typename decltype(value)::value_type) == 1)
            seconds = _ZN3WTF18charactersToDoubleEPKhmPb(reinterpret_cast<const unsigned char*>(value.data()), value.size(), &ok);
        else
            seconds = _ZN3WTF18charactersToDoubleEPKDsmPb(value.data(), value.size(), &ok);
        return ok ? OptionalTime(seconds) : std::nullopt;
    });
}

}  // namespace NKWebKit::WebCoreAbi

extern "C" {

const NKWebKit::WtfAbi::URL& APS5_VABI _ZNK7WebCore20ResourceResponseBase3urlEv(const ResourceResponseBase* self) {
    return Checked(self).url;
}

const NKWebKit::WebCoreAbi::StringSlot& APS5_VABI _ZNK7WebCore20ResourceResponseBase8mimeTypeEv(const ResourceResponseBase* self) {
    return Checked(self).mimeType;
}

long long APS5_VABI _ZNK7WebCore20ResourceResponseBase21expectedContentLengthEv(const ResourceResponseBase* self) {
    return Checked(self).expectedContentLength;
}

const NKWebKit::WebCoreAbi::StringSlot& APS5_VABI _ZNK7WebCore20ResourceResponseBase16textEncodingNameEv(const ResourceResponseBase* self) {
    return Checked(self).textEncodingName;
}

const NKWebKit::WebCoreAbi::StringSlot& APS5_VABI _ZNK7WebCore20ResourceResponseBase14httpStatusTextEv(const ResourceResponseBase* self) {
    return Checked(self).httpStatusText;
}

const NKWebKit::WebCoreAbi::StringSlot& APS5_VABI _ZNK7WebCore20ResourceResponseBase11httpVersionEv(const ResourceResponseBase* self) {
    return Checked(self).httpVersion;
}

const NKWebKit::WebCoreAbi::ResponseHeaderStorage& APS5_VABI _ZNK7WebCore20ResourceResponseBase16httpHeaderFieldsEv(const ResourceResponseBase* self) {
    return Checked(self).httpHeaderFields;
}

bool APS5_VABI _ZNK7WebCore20ResourceResponseBase14isInHTTPFamilyEv(const ResourceResponseBase* self) {
    const auto& url = Checked(self).url;
    if (!url.impl || !(url.bits & 1)) return false;
    NKWebKit::WtfAbi::StringView view{url.impl->data, url.impl->length, !!(url.impl->hashAndFlags & 4)};
    return _ZN3WTF22protocolIsInHTTPFamilyENS_10StringViewE(view);
}

void APS5_VABI _ZN7WebCore20ResourceResponseBase18addHTTPHeaderFieldENS_14HTTPHeaderNameERKN3WTF6StringE(ResourceResponseBase* self, ProgramHeaderName name, const String& value) {
    UpdateCommonHeader_nid_no_patch(Checked(self).httpHeaderFields, name, value, true);
}

void APS5_VABI _ZN7WebCore20ResourceResponseBase18addHTTPHeaderFieldERKN3WTF6StringES4_(ResourceResponseBase* self, const String& name, const String& value) {
    _ZN7WebCore13HTTPHeaderMap3addERKN3WTF6StringES4_(&Checked(self).httpHeaderFields, name, value);
}

void APS5_VABI _ZN7WebCore20ResourceResponseBase18setHTTPHeaderFieldENS_14HTTPHeaderNameERKN3WTF6StringE(ResourceResponseBase* self, ProgramHeaderName name, const String& value) {
    UpdateCommonHeader_nid_no_patch(Checked(self).httpHeaderFields, name, value, false);
}

void APS5_VABI _ZN7WebCore20ResourceResponseBase18setHTTPHeaderFieldERKN3WTF6StringES4_(ResourceResponseBase* self, const String& name, const String& value) {
    _ZN7WebCore13HTTPHeaderMap3setERKN3WTF6StringES4_(&Checked(self).httpHeaderFields, name, value);
}

String APS5_VABI _ZNK7WebCore20ResourceResponseBase15httpHeaderFieldENS_14HTTPHeaderNameE(const ResourceResponseBase* self, ProgramHeaderName name) {
    return Header(self, name);
}

bool APS5_VABI _ZNK7WebCore20ResourceResponseBase8isHTTP09Ev(const ResourceResponseBase* self) {
    return VisitString(Checked(self).httpVersion.impl, [](auto value) { return MatchesAscii(value.substr(0, 8), "HTTP/0.9"); });
}

bool APS5_VABI _ZNK7WebCore20ResourceResponseBase12isAttachmentEv(const ResourceResponseBase* self) {
    return IsAttachment(Header(self, HTTPHeaderName::ContentDisposition));
}

bool APS5_VABI _ZNK7WebCore20ResourceResponseBase24isAttachmentWithFilenameEv(const ResourceResponseBase* self) {
    const auto disposition = Header(self, HTTPHeaderName::ContentDisposition);
    return IsAttachment(disposition)
        && VisitString(disposition.impl, [](auto value) { return FilenameParameter(value).has_value(); });
}

String APS5_VABI _ZNK7WebCore20ResourceResponseBase17suggestedFilenameEv(const ResourceResponseBase* self) {
    return Filename(Header(self, HTTPHeaderName::ContentDisposition));
}

String APS5_VABI _ZN7WebCore20ResourceResponseBase25sanitizeSuggestedFilenameERKN3WTF6StringE(const String& filename) {
    if (IsEmpty(filename)) return filename;
    return VisitString(filename.impl, [](auto value) { return SanitizeFilename(value); });
}

bool APS5_VABI _ZNK7WebCore20ResourceResponseBase23hasCacheValidatorFieldsEv(const ResourceResponseBase* self) {
    return !IsEmpty(Header(self, HTTPHeaderName::LastModified)) || !IsEmpty(Header(self, HTTPHeaderName::ETag));
}

bool APS5_VABI _ZNK7WebCore20ResourceResponseBase27cacheControlContainsNoCacheEv(const ResourceResponseBase* self) {
    return CacheControl(self).noCache;
}

bool APS5_VABI _ZNK7WebCore20ResourceResponseBase27cacheControlContainsNoStoreEv(const ResourceResponseBase* self) {
    return CacheControl(self).noStore;
}

bool APS5_VABI _ZNK7WebCore20ResourceResponseBase29cacheControlContainsImmutableEv(const ResourceResponseBase* self) {
    return CacheControl(self).immutable;
}

bool APS5_VABI _ZNK7WebCore20ResourceResponseBase34cacheControlContainsMustRevalidateEv(const ResourceResponseBase* self) {
    return CacheControl(self).mustRevalidate;
}

ReturnedPair APS5_VABI _ZNK7WebCore20ResourceResponseBase18cacheControlMaxAgeEv(void* first, const void* second) {
    return ReturnTime(first, second, NKWebKit::WebCoreAbi::ResponseMaxAge);
}

ReturnedPair APS5_VABI _ZNK7WebCore20ResourceResponseBase32cacheControlStaleWhileRevalidateEv(void* first, const void* second) {
    return ReturnTime(first, second, NKWebKit::WebCoreAbi::ResponseStaleWhileRevalidate);
}

ReturnedPair APS5_VABI _ZNK7WebCore20ResourceResponseBase4dateEv(void* first, const void* second) {
    return ReturnTime(first, second, NKWebKit::WebCoreAbi::ResponseDate);
}

ReturnedPair APS5_VABI _ZNK7WebCore20ResourceResponseBase7expiresEv(void* first, const void* second) {
    return ReturnTime(first, second, NKWebKit::WebCoreAbi::ResponseExpires);
}

ReturnedPair APS5_VABI _ZNK7WebCore20ResourceResponseBase12lastModifiedEv(void* first, const void* second) {
    return ReturnTime(first, second, NKWebKit::WebCoreAbi::ResponseLastModified);
}

ReturnedPair APS5_VABI _ZNK7WebCore20ResourceResponseBase3ageEv(void* first, const void* second) {
    return ReturnTime(first, second, NKWebKit::WebCoreAbi::ResponseAge);
}

}
