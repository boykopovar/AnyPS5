/* Derived from https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/WebCore/platform/network/curl/CookieUtil.cpp */
/*
 * Copyright (C) 2018 Sony Interactive Entertainment Inc.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 * notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 * notice, this list of conditions and the following disclaimer in the
 * documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. AND ITS CONTRIBUTORS ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
 * WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
 * DISCLAIMED. IN NO EVENT SHALL APPLE INC. OR ITS CONTRIBUTORS BE LIABLE FOR ANY
 * DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
 * (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
 * LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON
 * ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
 * SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "prx/libSceNKWebKit/src/CookieUtil.hpp"

#include "prx/libSceIcu/Properties.hpp"
#include "prx/libSceNKWebKit/include/InventoryExports.hpp"
#include "prx/libSceNKWebKit/include/WtfValueExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <new>
#include <string>
#include <string_view>
#include <system_error>

namespace {

using NKWebKit::WebCoreAbi::Cookie;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringView;

constexpr double kMillisecondsPerSecond = 1000;

char16_t ToASCIILower(char16_t unit) {
    return unit >= u'A' && unit <= u'Z' ? static_cast<char16_t>(unit - u'A' + u'a') : unit;
}

bool IsSpaceOrNewline(char16_t unit) {
    constexpr std::int32_t whiteSpaceNeutral = 9;
    if (unit <= 0xFF) return unit == u' ' || (unit >= 0x9 && unit <= 0xD);
    return u_charDirection_nid_postfix(unit) == whiteSpaceNeutral;
}

std::u16string_view StripWhiteSpace(std::u16string_view text) {
    while (!text.empty() && IsSpaceOrNewline(text.front())) text.remove_prefix(1);
    while (!text.empty() && IsSpaceOrNewline(text.back())) text.remove_suffix(1);
    return text;
}

bool EqualsIgnoringASCIICase(std::u16string_view text, std::string_view lowercase) {
    return std::equal(text.begin(), text.end(), lowercase.begin(), lowercase.end(),
        [](char16_t unit, char expected) { return ToASCIILower(unit) == static_cast<unsigned char>(expected); });
}

String MakeString(std::u16string_view text) {
    if (text.empty()) return String(NKWebKit::WtfAbi::EmptyStringImpl());
    return _ZN3WTF10StringImpl6createEPKDsj(text.data(), static_cast<unsigned>(text.size()));
}

std::string LeadingASCII(std::u16string_view text) {
    constexpr char16_t lastASCII = 0x7f;
    const auto end = std::find_if(text.begin(), text.end(), [](char16_t unit) { return unit > lastASCII; });
    return {text.begin(), end};
}

std::optional<std::int64_t> ParseLeadingInteger(std::u16string_view text) {
    std::string characters = LeadingASCII(text);
    if (characters.starts_with("+-")) return std::nullopt;
    if (characters.starts_with('+')) characters.erase(0, 1);
    std::int64_t value = 0;
    if (std::from_chars(characters.data(), characters.data() + characters.size(), value).ec != std::errc{}) return std::nullopt;
    return value;
}

std::optional<double> ParseExpires(std::u16string_view text) {
    const String string = MakeString(text);
    constexpr unsigned lenientConversion = 0;
    const auto utf8 = _ZNK3WTF6String4utf8ENS_14ConversionModeE(&string, lenientConversion);
    const double milliseconds = _ZN3WTF37parseDateFromNullTerminatedCharactersEPKc(reinterpret_cast<const char*>(utf8.buffer + 1));
    if (std::isnan(milliseconds)) return std::nullopt;
    return milliseconds;
}

String CookieDomain(std::u16string_view attributeValue) {
    std::u16string domain;
    const StringView view{attributeValue.data(), static_cast<unsigned>(attributeValue.size()), false};
    const bool isHostname = attributeValue.find(u'.') != std::u16string_view::npos && !_ZN3WTF3URL15hostIsIPAddressENS_10StringViewE(view);
    if (isHostname && !attributeValue.starts_with(u'.')) domain = u'.';
    std::transform(attributeValue.begin(), attributeValue.end(), std::back_inserter(domain), ToASCIILower);
    return MakeString(domain);
}

void ParseCookieAttribute(std::u16string_view attribute, bool& hasMaxAge, Cookie& cookie) {
    const auto assignment = attribute.find(u'=');
    const auto name = StripWhiteSpace(attribute.substr(0, assignment));
    const auto value = assignment == std::u16string_view::npos ? std::u16string_view{} : StripWhiteSpace(attribute.substr(assignment + 1));
    if (EqualsIgnoringASCIICase(name, "httponly")) {
        cookie.httpOnly = true;
    } else if (EqualsIgnoringASCIICase(name, "secure")) {
        cookie.secure = true;
    } else if (EqualsIgnoringASCIICase(name, "domain")) {
        if (!value.empty()) cookie.domain = CookieDomain(value);
    } else if (EqualsIgnoringASCIICase(name, "max-age")) {
        const auto seconds = ParseLeadingInteger(value);
        if (!seconds) return;
        cookie.expires = {(_ZN3WTF8WallTime3nowEv().m_value + static_cast<double>(*seconds)) * kMillisecondsPerSecond, true};
        cookie.session = false;
        hasMaxAge = true;
    } else if (EqualsIgnoringASCIICase(name, "expires")) {
        if (hasMaxAge) return;
        const auto milliseconds = ParseExpires(value);
        if (!milliseconds) return;
        cookie.expires = {*milliseconds, true};
        cookie.session = false;
    } else if (EqualsIgnoringASCIICase(name, "path")) {
        if (value.starts_with(u'/')) cookie.path = MakeString(value);
    }
}

}  // namespace

namespace NKWebKit::WebCoreAbi {

std::optional<Cookie> ParseCookieHeader(const WtfAbi::String& cookieLine) {
    constexpr unsigned maximumCookieLine = 5000;
    const auto view = WtfAbi::ViewOf(cookieLine.impl);
    if (view.length >= maximumCookieLine) return std::nullopt;
    std::u16string units(view.length, u'\0');
    for (unsigned index = 0; index < view.length; ++index) units[index] = WtfAbi::CodeUnitAt(view, index);
    const std::u16string_view line = units;

    const auto pair = line.substr(0, line.find(u';'));
    const auto assignment = pair.find(u'=');
    const bool hasName = assignment != std::u16string_view::npos;
    Cookie cookie;
    cookie.name = MakeString(StripWhiteSpace(hasName ? pair.substr(0, assignment) : std::u16string_view{}));
    cookie.value = MakeString(StripWhiteSpace(hasName ? pair.substr(assignment + 1) : pair));
    cookie.session = true;

    bool hasMaxAge = false;
    for (std::size_t start = 0; start <= line.size();) {
        const auto end = std::min(line.find(u';', start), line.size());
        ParseCookieAttribute(line.substr(start, end - start), hasMaxAge, cookie);
        start = end + 1;
    }
    return cookie;
}

}  // namespace NKWebKit::WebCoreAbi

extern "C" NKWebKit::WtfAbi::String APS5_VABI _ZN7WebCore10CookieUtil17defaultPathForURLERKN3WTF3URLE(const NKWebKit::WtfAbi::URL* url) {
    using namespace NKWebKit::WtfAbi;
    auto view = _ZNK3WTF3URL4pathEv(url);
    String path = view.is8Bit
        ? _ZN3WTF10StringImpl6createEPKhj(static_cast<const unsigned char*>(view.data), view.length)
        : _ZN3WTF10StringImpl6createEPKDsj(static_cast<const char16_t*>(view.data), view.length);
    auto character = [&](unsigned index) -> char16_t {
        return view.is8Bit ? static_cast<const unsigned char*>(path.impl->data)[index]
            : static_cast<const char16_t*>(path.impl->data)[index];
    };
    auto slash = [] {
        static constexpr unsigned char characters[] = "/";
        return String(new (_ZN3WTF10fastMallocEm(sizeof(StringImpl))) StringImpl{2, 1, characters, 4});
    };
    if (!view.length || character(0) != '/') return slash();
    unsigned lastSlashPosition = view.length - 1;
    while (character(lastSlashPosition) != '/') --lastSlashPosition;
    if (!lastSlashPosition) return slash();
    return _ZN3WTF10StringImpl9substringEjj(path.impl, 0, lastSlashPosition);
}
